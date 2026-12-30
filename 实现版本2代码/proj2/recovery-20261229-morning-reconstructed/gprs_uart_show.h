#ifndef __H__
#define __H__
#include <stdio.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <termios.h>
#include <unistd.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>



#define LEN       24
#define N         128
#define DEBUG     0
//GPRS
#define TXT_MODE  "AT+CMGF=1\r"
#define CHI_MODE  "AT+CMGF=0\r"
#define SET_TE    "AT+CSCS=\"GSM\"\r"
#define HAND_UP   "AT+CHUP\r"
//GPS
#define GPS_START "AT+QGPS=1\r"
#define GPS_END   "AT+QGPSEND\r"


char phone_num[15];
char msg_content[256];

/*相关函数声明*/
extern int gprs_tty_usb_open(void);
extern int gps_tty_usb_open(void);
extern void tty_usb_close(int fd);
extern int baud_choose(int baud);
extern int tty_usb_set(int fd, int baud, int size, int stop);
extern int gprs_option_handle(int gprs_mode_num , int fd);
extern int msg_option_handle(int fd);
extern unsigned char uart_menu_show(void);
extern unsigned char gps_uart_menu_show(void);
extern int msg_menu_show(void);
extern char* phone_menu_show(char phone_num[12]);
extern void gps_menu_show(int fd);
extern int gprs_menu_show(void);
extern void gps_reset_menu_show(void);
extern int goodbye_menu_show(void);
extern void msg_send_success_show(void);
extern char* msg_content_show(char msg_content[256]);
extern int string_compare(char ch1[N]);
extern int string_compare_error(char ch1[N]);
extern void gps_data_show(char gps_data[512], int second);
extern int tty_usb_set_1(int fd);
extern int gps0_menu_show(void);

#endif 
