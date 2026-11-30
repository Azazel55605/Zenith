#include "ui.h"
#include "../include/zenith_style.h"
#include "../include/zenith_settings.h"
#include "../include/zenith_system_settings.h"

#ifndef ZUI_WITH_LIBC
/* Compiler-emitted structure initialization/copy helpers for freestanding clients. */
void *memset(void *destination,int value,unsigned long size){
    unsigned char *p=destination;for(unsigned long i=0;i<size;i++)p[i]=(unsigned char)value;return destination;
}
void *memcpy(void *destination,const void *source,unsigned long size){
    unsigned char *d=destination;const unsigned char *s=source;
    for(unsigned long i=0;i<size;i++)d[i]=s[i];
    return destination;
}
#endif

/* Package-installed icons: read one bounded root-owned file through the native ABI. The chosen icon set (style field
 * 17: Zenith, Bold or Fine) is looked up in its own folder first; a set that lacks an icon falls back to the default. */
static int icon_set;   /* 0 default, 1 bold, 2 fine */
static long icon_file(const char *folder,const char *name,unsigned char *out,unsigned long capacity);
static long package_icon(const char *name,unsigned char *out,unsigned long capacity){
    if(icon_set==1||icon_set==2){long r=icon_file(icon_set==1?"bold/":"fine/",name,out,capacity);if(r>0)return r;}
    return icon_file("",name,out,capacity);
}
static long icon_file(const char *folder,const char *name,unsigned char *out,unsigned long capacity){
    char path[96]="/usr/share/zenith/icons/";unsigned long n=24;
    for(unsigned long i=0;folder[i];i++)path[n++]=folder[i];
    for(unsigned long i=0;name[i];i++)if(n<sizeof(path)-5)path[n++]=name[i];
    path[n++]='.';path[n++]='z';path[n++]='i';path[n++]='c';path[n]=0;
    long fd=zenith_call(2,(unsigned long)path,n,0);
    if(fd<0)return fd;
    unsigned long total=0;long r=0;
    while(total<capacity){
        unsigned long chunk=capacity-total>4096?4096:capacity-total;
        r=zenith_call(0,(unsigned long)fd,(unsigned long)(out+total),chunk);
        if(r<=0)break;
        total+=(unsigned long)r;
    }
    zenith_call(3,(unsigned long)fd,0,0);
    return r<0?r:(long)total;
}
long zui_motion_clock(void){return zenith_call(628,0,0,0);}
void zui_icons_use_packages(void){zui_icon_source(package_icon);}
int zui_apply_appearance(struct zui *u){
    struct zenith_appearance a={0};struct zenith_scoped_appearance scoped={0};struct zenith_material_settings materials={0};
    int personal=zenith_scoped_appearance_read(1,&scoped)==0,background=0;
    if(personal)a=scoped.appearance;
    else if(zenith_appearance_read(&a))return 0;
    if(a.version!=1||a.active_mode>1||a.active_accent>5)return 0;
    if(personal)background=(scoped.materials.saved&5)==5;
    else if(!zenith_material_settings_read(&materials))background=(materials.saved&5)==5;
    unsigned int surface=u->theme.surface,accent=u->theme.accent;int was=u->full_background;
    zui_appearance(u,(int)a.active_mode,(int)a.active_accent);
    const unsigned int *p=a.palette[a.active_mode][a.active_accent];
    u->theme=(struct zui_theme){p[0],p[1],p[2],p[3],p[4],p[5],p[6],p[7]};
    u->full_background=background;
    if(surface==u->theme.surface&&accent==u->theme.accent&&was==background)return 0;
    u->dirty=1;return 1;
}
int zui_apply_style(struct zui *u){
    static struct zenith_style_list l;int changed=0;
    if(!zenith_style_list(11,&l)&&l.version==1&&l.current<3&&(int)l.current!=u->widget_style){u->widget_style=(int)l.current;changed=1;}
    if(!zenith_style_list(12,&l)&&l.version==1&&l.current<3&&(int)l.current!=u->button_style){u->button_style=(int)l.current;changed=1;}
    /* A new icon set: drop the cached icons so they load from its folder. */
    if(!zenith_style_list(17,&l)&&l.version==1&&l.current<3&&(int)l.current!=icon_set){icon_set=(int)l.current;zui_icon_source(package_icon);changed=1;}
    if(changed)u->dirty=1;
    return changed;
}
int zui_apply_motion(struct zui *u,long clock){
    static struct zenith_system_settings settings;
    zui_apply_style(u);
    if(clock<0||zenith_system_settings_read(&settings))return 0;
    int percent=zui_motion_percent(settings.version==2?settings.animation:0);
    if(percent==u->motion_percent)return 0;
    u->motion_percent=percent;return 1;
}
/* Programs that call zenith_gui_resize_enable_compact (kernel 0.0.84) can be
 * asked for sizes down to 320x240; the kernel sends others nothing below 600x480. */
#define ZUI_COMPACT_WIDTH 320
#define ZUI_COMPACT_HEIGHT 240
int zui_apply_viewport(struct zui *u,long handle,unsigned long capacity){
    struct zenith_viewport v={0};
    if(zenith_gui_viewport(handle,&v)||v.version!=1||!(v.flags&1)||v.width<ZUI_COMPACT_WIDTH||v.height<ZUI_COMPACT_HEIGHT||v.width>ZUI_MAX_WIDTH||v.height>ZUI_MAX_HEIGHT)return -1;
    if(v.width==(unsigned int)u->width&&v.height==(unsigned int)u->height)return 0;
    unsigned int *pixels=u->pixels;
    if((unsigned long)v.width*v.height>ZUI_MAX_PIXELS){zenith_gui_resize_refuse(handle);return 0;}
    if((unsigned long)v.width*v.height>capacity){
        long buffer=zenith_gui_buffer((unsigned long)v.width*v.height*4);
        if(buffer<0){zenith_gui_resize_refuse(handle);return 0;}
        pixels=(unsigned int *)buffer;
    }
    long r=zenith_gui_resize_accept(handle,&v);
    if(r==-11)return 0;
    if(r){zenith_gui_resize_refuse(handle);return 0;}
    u->pixels=pixels;
    if(!zui_resize(u,(int)v.width,(int)v.height,ZUI_MAX_PIXELS))return -1;
    u->dirty=1;return 1;
}
int zui_window_closed(long handle){
    struct zenith_gui_event e={0};
    return zenith_gui_poll(handle,&e)>0&&e.type==Z_GUI_CLOSE;
}
