#ifndef PORTABLE_TEST_DISPLAY_H
#define PORTABLE_TEST_DISPLAY_H
enum {PSP_DISPLAY_PIXEL_FORMAT_565=0,PSP_DISPLAY_PIXEL_FORMAT_8888=3};
enum {PSP_DISPLAY_SETBUF_NEXTVSYNC=1};
int sceDisplaySetMode(int,int,int);
int sceDisplaySetFrameBuf(const void *,int,int,int);
#endif
