//
// Console input and output, to the uart.
// Reads are line at a time.
// Implements special input characters:
//   newline -- end of line
//   control-h -- backspace
//   control-u -- kill line
//   control-d -- end of file
//   control-p -- print process list
//

#include <stdarg.h>

#include "types.h"
#include "param.h"
#include "spinlock.h"
#include "sleeplock.h"
#include "fs.h"
#include "file.h"
#include "memlayout.h"
#include "riscv.h"
#include "defs.h"
#include "proc.h"

#define BACKSPACE 0x100
#define C(x)  ((x)-'@')  // Control-x

//
// send one character to the uart.
// called by printf(), and to echo input characters,
// but not from write().
//
void
consputc(int c)
{
  if(c == BACKSPACE){
    // if the user typed backspace, overwrite with a space.
    uartputc_sync('\b'); uartputc_sync(' '); uartputc_sync('\b');
  } else {
    uartputc_sync(c);
  }
}

struct {
  struct spinlock lock;

  // input
#define INPUT_BUF_SIZE 128
  char buf[INPUT_BUF_SIZE];
  uint r;  // Read index
  uint w;  // Write index
  uint e;  // Edit index
} cons;

//
// user write()s to the console go here.
//
int
consolewrite(int user_src, uint64 src, int n)
{
  int i;

  for(i = 0; i < n; i++){
    char c;
    if(either_copyin(&c, user_src, src+i, 1) == -1)
      break;
    uartputc(c);
  }

  return i;
}

//
// user read()s from the console go here.
// copy (up to) a whole input line to dst.
// user_dist indicates whether dst is a user
// or kernel address.
//
int
consoleread(int user_dst, uint64 dst, int n)
{
  uint target;
  int c;
  char cbuf;

  target = n;
  acquire(&cons.lock);
  while(n > 0){
    // wait until interrupt handler has put some
    // input into cons.buffer.
    while(cons.r == cons.w){
      if(killed(myproc())){
        release(&cons.lock);
        return -1;
      }
      sleep(&cons.r, &cons.lock);
    }

    c = cons.buf[cons.r++ % INPUT_BUF_SIZE];

    if(c == C('D')){  // end-of-file
      if(n < target){
        // Save ^D for next time, to make sure
        // caller gets a 0-byte result.
        cons.r--;
      }
      break;
    }

    // copy the input byte to the user-space buffer.
    cbuf = c;
    if(either_copyout(user_dst, dst, &cbuf, 1) == -1)
      break;

    dst++;
    --n;

    if(c == '\n'){
      // a whole line has arrived, return to
      // the user-level read().
      break;
    }
  }
  release(&cons.lock);

  return target - n;
}

//
// the console input interrupt handler.
// uartintr() calls this for input character.
// do erase/kill processing, append to cons.buf,
// wake up consoleread() if a whole line has arrived.
//
void
consoleintr(int c)
{
  acquire(&cons.lock);

  static int esc_seq = -1;
  static uint e_end = 0;  // rightmost edit position in current line

#define HIST_MAX 16
  static char hist[HIST_MAX][INPUT_BUF_SIZE];
  static int hist_next = 0;   // total entries ever saved
  static int hist_pos = -1;   // -1 = not browsing history
  static char hist_save[INPUT_BUF_SIZE];
  static uint hist_save_len = 0;
  int i, len;
  uint pos;

  // ESC sequence state machine (ESC [ A/B/C/D = arrow keys)
  if(c == '\033') {
    esc_seq = 0;
    goto done;
  } else if(esc_seq == 0) {
    if(c == '[') {
      esc_seq = 1;
      goto done;
    }
    esc_seq = -1;
  } else if(esc_seq == 1) {
    esc_seq = -1;
    switch(c) {
    case 'A':  // Up arrow — browse history backward
      if(hist_next == 0)
        break;
      if(hist_pos == -1) {
        // Save current input before browsing
        len = 0;
        for(pos = cons.r; pos < e_end; pos++)
          hist_save[len++] = cons.buf[pos % INPUT_BUF_SIZE];
        hist_save[len] = 0;
        hist_save_len = len;
        hist_pos = hist_next - 1;
      } else if(hist_pos > 0 && hist_pos > hist_next - HIST_MAX) {
        hist_pos--;
      } else {
        break;  // at oldest entry
      }
      goto display_hist;

    case 'B':  // Down arrow — browse history forward
      if(hist_pos == -1)
        break;
      if(hist_pos < hist_next - 1) {
        hist_pos++;
        goto display_hist;
      }
      // Past newest: restore saved line
      hist_pos = -1;
      // fall through to display saved line
display_hist: ;
      // Move cursor to end of visible line
      while(cons.e < e_end) {
        consputc(cons.buf[cons.e % INPUT_BUF_SIZE]);
        cons.e++;
      }
      // Erase all user input from screen
      len = cons.e - cons.r;
      for(i = 0; i < len; i++)
        consputc(BACKSPACE);
      // Echo the new line
      {
        char *line = (hist_pos >= 0) ? hist[hist_pos % HIST_MAX] : hist_save;
        int slen = (hist_pos >= 0) ? strlen(line) : (int)hist_save_len;
        for(i = 0; i < slen; i++)
          consputc(line[i]);
        // Update cons.buf
        cons.e = cons.r;
        for(i = 0; i < slen; i++)
          cons.buf[cons.e++ % INPUT_BUF_SIZE] = line[i];
        e_end = cons.e;
      }
      break;

    case 'C':  // Right arrow
      if(cons.e < e_end) {
        consputc(cons.buf[cons.e % INPUT_BUF_SIZE]);
        cons.e++;
      }
      break;
    case 'D':  // Left arrow
      if(cons.e > cons.r && cons.buf[(cons.e-1) % INPUT_BUF_SIZE] != '\n') {
        cons.e--;
        consputc('\b');
      }
      break;
    }
    goto done;
  }

  switch(c){
    case C('P'):  // Print process list.
      procdump();
      break;
    case C('U'):  // Kill line.
      while(cons.e != cons.w &&
            cons.buf[(cons.e-1) % INPUT_BUF_SIZE] != '\n'){
        cons.e--;
        consputc(BACKSPACE);
      }
      e_end = cons.e;
      break;
    case C('H'): // Backspace
    case '\x7f': // Delete key
      if(cons.e != cons.w){
        if(cons.e < e_end){
          // In middle: delete char left of cursor, shift remaining left
          cons.e--;
          consputc('\b');  // visual cursor to deletion point
          e_end--;
          for(i = cons.e; i < e_end; i++)
            cons.buf[i % INPUT_BUF_SIZE] = cons.buf[(i + 1) % INPUT_BUF_SIZE];
          for(i = cons.e; i < e_end; i++)
            consputc(cons.buf[i % INPUT_BUF_SIZE]);
          consputc(' ');   // clear trailing character
          for(i = cons.e; i <= e_end; i++)
            consputc('\b');  // cursor back to insertion point
        } else {
          // At end: simple backspace
          cons.e--;
          e_end--;
          consputc(BACKSPACE);
        }
      }
      break;
    default:
      if(c != 0 && cons.e - cons.r < INPUT_BUF_SIZE){
        c = (c == '\r') ? '\n' : c;
        if(cons.e < e_end) {
          for (int i = e_end - 1; i >= cons.e; i--)
            cons.buf[(i + 1) % INPUT_BUF_SIZE] = cons.buf[i % INPUT_BUF_SIZE];
        }
        cons.buf[cons.e % INPUT_BUF_SIZE] = c;
        e_end++;
        for (int i = cons.e; i < e_end; i++)
          consputc(cons.buf[i % INPUT_BUF_SIZE]);
        for (int i = cons.e; i < e_end - 1; i++)
          consputc('\b');
        cons.e++;

        if(c == '\n' || c == C('D') || cons.e-cons.r == INPUT_BUF_SIZE){
          // Save non-empty line to history (only on '\n')
          if(c == '\n') {
            int linelen = cons.e - cons.r - 1;
            if(linelen > 0) {
              char *dst = hist[hist_next % HIST_MAX];
              for(i = 0; i < linelen; i++)
                dst[i] = cons.buf[(cons.r + i) % INPUT_BUF_SIZE];
              dst[linelen] = 0;
              hist_next++;
            }
            hist_pos = -1;
          }
          // wake up consoleread() if a whole line (or end-of-file)
          // has arrived.
          cons.w = cons.e;
          e_end = cons.e;
          wakeup(&cons.r);
        }
      }
      break;
    }
done:

  release(&cons.lock);
}

void
consoleinit(void)
{
  initlock(&cons.lock, "cons");

  uartinit();

  // connect read and write system calls
  // to consoleread and consolewrite.
  devsw[CONSOLE].read = consoleread;
  devsw[CONSOLE].write = consolewrite;
}
