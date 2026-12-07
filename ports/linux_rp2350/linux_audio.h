#ifndef MMBASIC_LINUX_RP2350_AUDIO_H
#define MMBASIC_LINUX_RP2350_AUDIO_H

/* Advance finite PLAY TONE deadlines and completion interrupts. */
void linux_audio_service(void);

/* Stop audio and close /dev/sound on normal exit. */
void linux_audio_shutdown(void);

/* Async-signal-safe teardown on fatal signals: closes /dev/sound so the
 * kernel driver silences core 1 immediately. */
void linux_audio_emergency_shutdown(void);

#endif /* MMBASIC_LINUX_RP2350_AUDIO_H */
