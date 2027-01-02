/*
	The app's audio session: the game is heard with the ring/silent switch
	on silent, as a game the player started should be, and mixes with music
	or podcasts other apps are playing instead of stopping them.
*/

#import <AVFoundation/AVFoundation.h>
#include <stdatomic.h>

// Set while a phone call, an alarm or Siri has taken the audio session. The notification may come
// on any thread, so the game's frame loop reads the flag and pauses OpenAL itself (SDLLaunchIOS.cpp).
static atomic_int Interrupted;

int IOSAudio_Interrupted(void)
{
  return atomic_load(&Interrupted);
}

void IOSAudio_PlayWhenSilent(void)
{
  @autoreleasepool {
    static dispatch_once_t Once;
    dispatch_once(&Once, ^{
      [[NSNotificationCenter defaultCenter] addObserverForName:AVAudioSessionInterruptionNotification
                                                        object:nil
                                                         queue:nil
                                                    usingBlock:^(NSNotification *note) {
        NSNumber *type = note.userInfo[AVAudioSessionInterruptionTypeKey];
        atomic_store(&Interrupted, type && type.unsignedIntegerValue == AVAudioSessionInterruptionTypeBegan);
      }];
    });
    AVAudioSession *session = [AVAudioSession sharedInstance];
    NSError *error = nil;
    if (![session setCategory:AVAudioSessionCategoryPlayback
                  withOptions:AVAudioSessionCategoryOptionMixWithOthers
                        error:&error])
      NSLog(@"UT2004: audio session category: %@", error);
    if (![session setActive:YES error:&error])
      NSLog(@"UT2004: audio session: %@", error);
    else
      // iOS doesn't always send the end of an interruption; a session that activates again is back.
      atomic_store(&Interrupted, 0);
  }
}
