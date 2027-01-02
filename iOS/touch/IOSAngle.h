/* The game draws through ANGLE (OpenGL ES 3 on Metal) on iOS, not through
   Apple's OpenGL ES. Apple's is deprecated and runs on top of Metal itself,
   at a high CPU cost per draw: the timing log showed the drawing's setup, not
   the GPU, taking most of a slow frame. ANGLE's Metal backend takes the same
   OpenGL ES 3 calls and shaders, so the renderer (OpenGLDrv) is unchanged.

   SDL keeps the window, the events, the sound and the controllers; this file
   owns the GL context, the drawable (a CAMetalLayer from SDL_Metal_CreateView)
   and the present. Each call stands in for the SDL_GL_* one it is named after.
   As in the owner's Jedi Knight port (src/Platform/iOS/iosAngle.c). */

#ifndef UT2004_IOSANGLE_H
#define UT2004_IOSANGLE_H

#ifdef __cplusplus
extern "C" {
#endif

struct SDL_Window;

/* The EGL display, a surface on the window's Metal layer and an ES 3.0 context,
   made current. 1 on success; 0 with the reason in IOSAngle_GetError. */
int IOSAngle_CreateContext(struct SDL_Window *pWindow);
/* Context, surface, display and the Metal view, in that order. */
void IOSAngle_DestroyContext(void);
/* eglSwapBuffers. 1 if it presented, or if it skipped the present in the background. */
int IOSAngle_SwapBuffers(void);
/* The app is going to or in the background (1) or back in front (0): presents are skipped meanwhile. */
void IOSAngle_SetInBackground(int bInBackground);
/* eglSwapInterval: 0 doesn't wait for the screen, 1 does. */
void IOSAngle_SetSwapInterval(int interval);
/* eglGetProcAddress, for the GL extensions' functions. */
void *IOSAngle_GetProcAddress(const char *name);
/* The window the context draws to (NULL before IOSAngle_CreateContext). */
struct SDL_Window *IOSAngle_Window(void);
/* A context is current. */
int IOSAngle_IsCurrent(void);
const char *IOSAngle_GetError(void);
/* The shader cache since the last call: entries found, not found, stored. */
void IOSAngle_CacheCounts(int *Hits, int *Misses, int *Stored);

#ifdef __cplusplus
}
#endif

#endif /* UT2004_IOSANGLE_H */
