// ANGLE (OpenGL ES 3 on Metal) for the game's drawing, see IOSAngle.h.

#include "IOSAngle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <atomic>
#include <mutex>
#include <string>


#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>

#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <EGL/eglext_angle.h>
#include <GLES3/gl3.h>

static SDL_MetalView GMetalView = NULL;
static SDL_Window   *GWindow    = NULL;
static EGLDisplay    GDisplay   = EGL_NO_DISPLAY;
static EGLSurface    GSurface   = EGL_NO_SURFACE;
static EGLContext    GContext   = EGL_NO_CONTEXT;
static char          GError[256] = "";

static int Fail(const char *What)
{
	snprintf(GError, sizeof(GError), "%s (EGL error 0x%04x)", What, (unsigned)eglGetError());
	SDL_Log("IOSAngle: %s", GError);
	return 0;
}

const char *IOSAngle_GetError(void)
{
	return GError;
}

// ANGLE picks its backend per display: Metal is asked for by name, so a later
// ANGLE that would default to something else still does what was tested.
static EGLDisplay MetalDisplay(void)
{
	PFNEGLGETPLATFORMDISPLAYEXTPROC GetPlatformDisplay =
		(PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
	if (GetPlatformDisplay)
	{
		const EGLint Attribs[] = { EGL_PLATFORM_ANGLE_TYPE_ANGLE, EGL_PLATFORM_ANGLE_TYPE_METAL_ANGLE, EGL_NONE };
		EGLDisplay Display = GetPlatformDisplay(EGL_PLATFORM_ANGLE_ANGLE, (void *)EGL_DEFAULT_DISPLAY, Attribs);
		if (Display != EGL_NO_DISPLAY)
			return Display;
		SDL_Log("IOSAngle: no Metal display, trying the default one");
	}
	return eglGetDisplay(EGL_DEFAULT_DISPLAY);
}

/*-----------------------------------------------------------------------------
	The shader cache. ANGLE turns each OpenGL ES shader into Metal's the first time it is used,
	which held loading screens up for seconds and made the start slow. Given a cache
	(EGL_ANDROID_blob_cache) it keeps what it made: one file per entry in Library/Caches/ANGLE,
	the key inside it too, so a file that doesn't match is a miss. ANGLE may call these from
	its compile threads.
-----------------------------------------------------------------------------*/

static std::string GCacheDir;
static std::mutex GCacheLock;
static std::atomic<int> GCacheHits(0), GCacheMisses(0), GCacheStored(0);

static std::string CachePath(const void *Key, EGLsizeiANDROID KeySize)
{
	unsigned long long Hash = 14695981039346656037ull;
	for (EGLsizeiANDROID i = 0; i < KeySize; i++)
		Hash = (Hash ^ ((const unsigned char *)Key)[i]) * 1099511628211ull;
	char Name[40];
	snprintf(Name, sizeof(Name), "/%016llx-%x", Hash, (unsigned)KeySize);
	return GCacheDir + Name;
}

static void CacheSet(const void *Key, EGLsizeiANDROID KeySize, const void *Value, EGLsizeiANDROID ValueSize)
{
	if (GCacheDir.empty() || KeySize <= 0 || ValueSize <= 0)
		return;
	std::lock_guard<std::mutex> Guard(GCacheLock);
	const std::string Path = CachePath(Key, KeySize), Temp = Path + ".tmp";
	FILE *f = fopen(Temp.c_str(), "wb");
	if (!f)
		return;
	const unsigned int Sizes[2] = { (unsigned)KeySize, (unsigned)ValueSize };
	const bool Ok = fwrite(Sizes, sizeof(Sizes), 1, f) == 1 && fwrite(Key, KeySize, 1, f) == 1 && fwrite(Value, ValueSize, 1, f) == 1;
	if (fclose(f) == 0 && Ok && rename(Temp.c_str(), Path.c_str()) == 0)
		GCacheStored++;
	else
		remove(Temp.c_str());
}

// The value's size, copied into Value only if it fits (ANGLE asks for the size first).
static EGLsizeiANDROID CacheGet(const void *Key, EGLsizeiANDROID KeySize, void *Value, EGLsizeiANDROID ValueSize)
{
	if (GCacheDir.empty() || KeySize <= 0)
		return 0;
	std::lock_guard<std::mutex> Guard(GCacheLock);
	FILE *f = fopen(CachePath(Key, KeySize).c_str(), "rb");
	if (!f)
	{
		GCacheMisses++;
		return 0;
	}
	unsigned int Sizes[2] = { 0, 0 };
	EGLsizeiANDROID Result = 0;
	if (fread(Sizes, sizeof(Sizes), 1, f) == 1 && Sizes[0] == (unsigned)KeySize && Sizes[1] > 0)
	{
		std::string Stored(KeySize, 0);
		if (fread(&Stored[0], KeySize, 1, f) == 1 && memcmp(Stored.data(), Key, KeySize) == 0)
		{
			Result = (EGLsizeiANDROID)Sizes[1];
			if (Value && ValueSize >= Result && fread(Value, Result, 1, f) != 1)
				Result = 0;
		}
	}
	fclose(f);
	if (Result && Value && ValueSize >= Result)
		GCacheHits++;
	else if (!Result)
		GCacheMisses++;
	return Result;
}

void IOSAngle_CacheCounts(int *Hits, int *Misses, int *Stored)
{
	*Hits = GCacheHits.exchange(0);
	*Misses = GCacheMisses.exchange(0);
	*Stored = GCacheStored.exchange(0);
}

static void StartCache(EGLDisplay Display)
{
	PFNEGLSETBLOBCACHEFUNCSANDROIDPROC SetFuncs =
		(PFNEGLSETBLOBCACHEFUNCSANDROIDPROC)eglGetProcAddress("eglSetBlobCacheFuncsANDROID");
	const char *Home = getenv("HOME");
	if (!SetFuncs || !Home)
	{
		SDL_Log("IOSAngle: no shader cache (%s)", SetFuncs ? "no HOME" : "no EGL_ANDROID_blob_cache");
		return;
	}
	GCacheDir = std::string(Home) + "/Library/Caches";
	mkdir(GCacheDir.c_str(), 0755);
	GCacheDir += "/ANGLE";
	mkdir(GCacheDir.c_str(), 0755);
	SetFuncs(Display, CacheSet, CacheGet);
}

int IOSAngle_CreateContext(SDL_Window *pWindow)
{
	GError[0] = 0;
	if (GContext != EGL_NO_CONTEXT)
		IOSAngle_DestroyContext();

	// A UIView whose layer is a CAMetalLayer, sized to the window in pixels (the window has
	// SDL_WINDOW_HIGH_PIXEL_DENSITY). ANGLE draws straight into it: no copy in between.
	GMetalView = SDL_Metal_CreateView(pWindow);
	if (!GMetalView)
	{
		snprintf(GError, sizeof(GError), "SDL_Metal_CreateView failed: %s", SDL_GetError());
		SDL_Log("IOSAngle: %s", GError);
		return 0;
	}
	void *Layer = SDL_Metal_GetLayer(GMetalView);
	if (!Layer)
	{
		snprintf(GError, sizeof(GError), "SDL_Metal_GetLayer failed: %s", SDL_GetError());
		SDL_Log("IOSAngle: %s", GError);
		IOSAngle_DestroyContext();
		return 0;
	}

	GDisplay = MetalDisplay();
	EGLint Major = 0, Minor = 0;
	if (GDisplay == EGL_NO_DISPLAY)
		return Fail("eglGetDisplay failed"), IOSAngle_DestroyContext(), 0;
	if (!eglInitialize(GDisplay, &Major, &Minor))
		return Fail("eglInitialize failed"), IOSAngle_DestroyContext(), 0;
	// (Before any context: ANGLE takes the cache functions only then.)
	StartCache(GDisplay);

	// (Metal's default of three drawables stays: with two, a frame waited for a free one and
	// the game was held to 30 frames a second.)

	// As OpenGLDrv asks SDL for elsewhere: 8888 colour, no depth or stencil (the scene's own
	// framebuffer has those, the window only receives the final copy), no multisampling.
	const EGLint ConfigAttribs[] =
	{
		EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
		EGL_SURFACE_TYPE,    EGL_WINDOW_BIT,
		EGL_RED_SIZE,        8,
		EGL_GREEN_SIZE,      8,
		EGL_BLUE_SIZE,       8,
		EGL_ALPHA_SIZE,      8,
		EGL_NONE
	};
	EGLConfig Config = NULL;
	EGLint NumConfigs = 0;
	if (!eglChooseConfig(GDisplay, ConfigAttribs, &Config, 1, &NumConfigs) || NumConfigs < 1)
		return Fail("eglChooseConfig found no ES 3 config"), IOSAngle_DestroyContext(), 0;

	GSurface = eglCreateWindowSurface(GDisplay, Config, (EGLNativeWindowType)Layer, NULL);
	if (GSurface == EGL_NO_SURFACE)
		return Fail("eglCreateWindowSurface failed"), IOSAngle_DestroyContext(), 0;

	const EGLint ContextAttribs[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 0, EGL_NONE };
	GContext = eglCreateContext(GDisplay, Config, EGL_NO_CONTEXT, ContextAttribs);
	if (GContext == EGL_NO_CONTEXT)
		return Fail("eglCreateContext failed"), IOSAngle_DestroyContext(), 0;
	if (!eglMakeCurrent(GDisplay, GSurface, GSurface, GContext))
		return Fail("eglMakeCurrent failed"), IOSAngle_DestroyContext(), 0;

	GWindow = pWindow;
	SDL_Log("IOSAngle: EGL %d.%d, %s / %s", Major, Minor,
		(const char *)glGetString(GL_RENDERER), (const char *)glGetString(GL_VERSION));
	return 1;
}

void IOSAngle_DestroyContext(void)
{
	if (GDisplay != EGL_NO_DISPLAY)
	{
		eglMakeCurrent(GDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
		if (GContext != EGL_NO_CONTEXT)
			eglDestroyContext(GDisplay, GContext);
		if (GSurface != EGL_NO_SURFACE)
			eglDestroySurface(GDisplay, GSurface);
		eglTerminate(GDisplay);
	}
	GContext = EGL_NO_CONTEXT;
	GSurface = EGL_NO_SURFACE;
	GDisplay = EGL_NO_DISPLAY;
	GWindow = NULL;
	// The view outlives the surface that draws into its layer.
	if (GMetalView)
	{
		SDL_Metal_DestroyView(GMetalView);
		GMetalView = NULL;
	}
}

// Set from the main thread by SDLLaunchIOS.cpp's event watch, read by the thread that presents.
static std::atomic<int> GInBackground(0);

void IOSAngle_SetInBackground(int bInBackground)
{
	GInBackground.store(bInBackground ? 1 : 0);
}

int IOSAngle_SwapBuffers(void)
{
	if (GDisplay == EGL_NO_DISPLAY || GSurface == EGL_NO_SURFACE)
		return 0;
	// A frame still drawn in the background (a map loading, the frame the app left in) must not
	// present: a backgrounded app gets no drawable, and asking for one can hold the thread up to a
	// second each time. The frame loop waits in WaitWhileInBackground before its next frame.
	if (GInBackground.load())
		return 1;
	return eglSwapBuffers(GDisplay, GSurface) ? 1 : 0;
}

void IOSAngle_SetSwapInterval(int interval)
{
	if (GDisplay != EGL_NO_DISPLAY)
		eglSwapInterval(GDisplay, interval ? 1 : 0);
}

void *IOSAngle_GetProcAddress(const char *name)
{
	return (void *)eglGetProcAddress(name);
}

SDL_Window *IOSAngle_Window(void)
{
	return GWindow;
}

int IOSAngle_IsCurrent(void)
{
	return GContext != EGL_NO_CONTEXT && eglGetCurrentContext() == GContext;
}
