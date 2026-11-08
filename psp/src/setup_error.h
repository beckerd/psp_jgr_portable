#ifndef JGR_SETUP_ERROR_H
#define JGR_SETUP_ERROR_H
#include <stddef.h>
#include <string.h>

/* Owned text only: the converter and its heap are unloaded before display. */
typedef struct {
    int code;
    char title[64],detail[192],file[192],action[256];
} JgrSetupError;
static inline void jgr_setup_error_copy(char *out,size_t size,const char *text)
{
    size_t i=0;
    if(text)for(;i+1<size && text[i];i++) {
        unsigned char c=(unsigned char)text[i];
        out[i]=c>=32 && c<127?(char)c:' ';
    }
    out[i]=0;
}
static inline void jgr_setup_error_set(JgrSetupError *out,int code,const char *title,
                                      const char *detail,const char *file,const char *action)
{
    memset(out,0,sizeof *out);out->code=code;
    jgr_setup_error_copy(out->title,sizeof out->title,title);
    jgr_setup_error_copy(out->detail,sizeof out->detail,detail);
    jgr_setup_error_copy(out->file,sizeof out->file,file);
    jgr_setup_error_copy(out->action,sizeof out->action,action);
}
#endif
