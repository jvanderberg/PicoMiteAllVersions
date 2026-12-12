#ifndef HOST_TERMINAL_H
#define HOST_TERMINAL_H

#ifdef __cplusplus
extern "C" {
#endif

void host_raw_mode_enter(void);
int host_raw_mode_is_active(void);
/* Console input is read byte by byte (host_read_byte_nonblock): the
 * terminal is in raw mode, or keys are injected from elsewhere. */
int host_input_is_raw(void);
/* Queue bytes for the console as if they had been typed: keys from a
 * window, as the terminal would send them (escape sequences and all). */
void host_terminal_inject(const char * bytes, int n);
int host_read_byte_nonblock(void);
int host_read_byte_blocking_ms(int ms);
void host_push_back_byte(int c);
int host_poll_break_key(int break_key);
int host_poll_select_key(int key);

/* Query the current terminal size. Returns 0 on success and writes rows/cols;
 * returns -1 if size can't be determined. */
int host_terminal_get_size(int * rows, int * cols);

#ifdef __cplusplus
}
#endif

#endif
