/* arm.h -- what Platform/arm's files share, and what the game's side (doom_arm.c, s_sound_arm.c, ...) has of the console's. */
#ifndef ARM_H
#define ARM_H
#include <stdint.h>

/* arm_sys.c */
int arm_cfg_int(const char *key, int def);              /* doom64.ini (next to the program): key=value lines */
void arm_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));       /* doom64.log; the last run's is doom64.prev.log */
void arm_log_flush(void);
uint64_t arm_now_ms(void);
void arm_exit_now(void) __attribute__((noreturn));
void arm_fpu_setup(void);                               /* every thread that runs the game's code */
void arm_display_beat(double us);                       /* the display showed a picture then */
int arm_pace(int fields);                               /* ends a picture: waits until that many of the display's 60ths are over; how many were */
void arm_pace_reset(void);                              /* something was loaded: that was not game time */
void arm_frame_done(void);                              /* once a picture */

/* arm_pads.c: all the pads together, as one with two sticks */
enum { AP_A = 1, AP_B = 2, AP_X = 4, AP_Y = 8, AP_WHITE = 16, AP_BLACK = 32, AP_BACK = 64, AP_START = 128, AP_LT = 256, AP_RT = 512, AP_LS = 1024, AP_RS = 2048,
       AP_DU = 4096, AP_DD = 8192, AP_DL = 16384, AP_DR = 32768 };
typedef struct { unsigned held; int lx, ly, rx, ry; } ArmPad;                   /* sticks -127..127, down and right positive */
void arm_pads_init(void);
void arm_pad_read(ArmPad *p);
void arm_pad_rumble(int strength, int ms);              /* 0..7 */

/* arm_save.c */
enum { SAVE_GAMES, SAVE_SETTINGS, SAVE_BUTTONS, SAVE_SLOTS };
int arm_save_read(int slot, void *to, int size);        /* 0: there is none */
void arm_save_write(int slot, const void *from, int size);
void arm_save_delete(int slot);
int arm_save_size(int slot);                            /* of its file, 0: none */
void arm_save_frame(void);
void arm_save_flush(void);

/* arm_audio.c plays what snd_mix_arm.c mixes: 48000 Hz, stereo */
#define MIX_RATE 48000
int arm_audio_init(void);
void arm_audio_report(char *out, int n);
void mix_init(void);
int mix_load(const uint8_t *wav, int size);             /* a sound's number, 0: none */
int mix_play(int sound, float left, float right, int loop);     /* its voice, -1: none; loop: the sample it goes on from, -1: it ends */
void mix_stop(int voice);
void mix_stop_all(void);
void mix_music(const char *path, int loop);             /* NULL: none */
void mix_music_volume(float v);
void mix_take(int16_t *out, int frames);

void doom_main(void);                                   /* the game (doom_arm.c) */
#endif
