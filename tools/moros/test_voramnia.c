#include "desktop.h"
#include "graphics.h"
#include "input.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
int main(void){
    struct desktop d,old;struct keyboard k={0};enum action a;
    desktop_init(&d,640,480);
    assert(!d.moros_open);
    moros_catalog cat;moros_game rows[4];moros_fields fields[4];
    assert(moros_catalog_init(&cat,rows,fields,4));
    assert(moros_catalog_import_archive(&cat,"wii","Wii Game","/games/test.wbfs")==MC_ADDED);
    moros_ui_bind_catalog(&d.moros,&cat);assert(d.moros.count==1);
    assert(keyboard_byte(&k,0x42,&a)&&a==MOROS);
    desktop_action(&d,a);assert(d.moros_open);
    desktop_action(&d,NEXT);assert(d.moros.view==MV_LIBRARY);
    moros_ui_char(&d.moros,'A',d.w,d.h,0,0);assert(d.moros.query_length==1);
    unsigned long n=640ul*480ul;
    uint32_t* pixels=calloc(n,sizeof(*pixels));assert(pixels);
    struct boot_info b={0};
    b.width=640;b.height=480;b.stride=640;b.format=1;b.framebuffer=(uintptr_t)pixels;b.framebuffer_size=n*4;
    draw_desktop(&b,&d);assert(graphics_writes()>0);
    old=d;
    desktop_action(&d,CLOSE_SETTINGS);assert(!d.moros_open);
    redraw_desktop(&b,&old,&d);assert(graphics_writes()>0);
    free(pixels);
    /* Render actual Voramnia framebuffer with explicit test-only game records at 1440p. */
    desktop_init(&d,2560,1440);
    assert(moros_catalog_import_archive(&cat,"apk","Android package","/games/test.apk")==MC_ADDED);
    assert(moros_catalog_import_archive(&cat,"ipa","iOS package","/games/test.ipa")==MC_ADDED);
    moros_game g={"42","Steam catalog example","","42",MOROS_STEAM,MOROS_STEAM_CLIENT,0,1};
    assert(moros_catalog_upsert(&cat,&g,MP_PC)==MC_ADDED);
    moros_ui_bind_catalog(&d.moros,&cat);desktop_action(&d,MOROS);
    n=2560ul*1440ul;pixels=calloc(n,sizeof(*pixels));assert(pixels);
    b.width=2560;b.height=1440;b.stride=2560;b.framebuffer=(uintptr_t)pixels;b.framebuffer_size=n*4;
    draw_desktop(&b,&d);
    FILE*f=fopen("moros-native-1440p-fixture.ppm","wb");assert(f);
    fprintf(f,"P6\n2560 1440\n255\n");
    for(unsigned long i=0;i<n;i++){uint32_t v=pixels[i];fputc((v>>16)&255,f);fputc((v>>8)&255,f);fputc(v&255,f);}
    assert(!fclose(f));
    /* An ordinary Moros selection redraw may not repaint outside its window. */
    old=d;moros_ui_key(&d.moros,MK_RIGHT,d.w,d.h,0,0);
    redraw_desktop(&b,&old,&d);uint64_t partial=graphics_writes();
    draw_desktop(&b,&d);uint64_t full=graphics_writes();
    printf("Moros QHD selection writes: partial=%llu full=%llu\n",(unsigned long long)partial,(unsigned long long)full);
    assert(partial>0&&partial<full/3);
    d.moros.card_width=352;d.moros.art_height=240;draw_desktop(&b,&d);
    f=fopen("moros-native-1440p-adaptive.ppm","wb");assert(f);
    fprintf(f,"P6\n2560 1440\n255\n");
    for(unsigned long i=0;i<n;i++){uint32_t v=pixels[i];fputc((v>>16)&255,f);fputc((v>>8)&255,f);fputc(v&255,f);}
    assert(!fclose(f));
    d.moros.view=MV_SETTINGS;moros_ui_key(&d.moros,MK_DOWN,d.w,d.h,0,0);
    draw_desktop(&b,&d);
    f=fopen("moros-native-1440p-settings.ppm","wb");assert(f);
    fprintf(f,"P6\n2560 1440\n255\n");
    for(unsigned long i=0;i<n;i++){uint32_t v=pixels[i];fputc((v>>16)&255,f);fputc((v>>8)&255,f);fputc(v&255,f);}
    assert(!fclose(f));free(pixels);
    desktop_init(&d,3840,2160);moros_ui_bind_catalog(&d.moros,&cat);desktop_action(&d,MOROS);
    n=3840ul*2160ul;pixels=calloc(n,sizeof(*pixels));assert(pixels);
    b.width=3840;b.height=2160;b.stride=3840;b.framebuffer=(uintptr_t)pixels;b.framebuffer_size=n*4;
    draw_desktop(&b,&d);
    f=fopen("moros-native-4k-library.ppm","wb");assert(f);
    fprintf(f,"P6\n3840 2160\n255\n");
    for(unsigned long i=0;i<n;i++){uint32_t v=pixels[i];fputc((v>>16)&255,f);fputc((v>>8)&255,f);fputc(v&255,f);}
    assert(!fclose(f));
    old=d;moros_ui_key(&d.moros,MK_RIGHT,d.w,d.h,0,0);redraw_desktop(&b,&old,&d);
    partial=graphics_writes();uint32_t* witness=malloc(n*4);assert(witness);memcpy(witness,pixels,n*4);
    draw_desktop(&b,&d);full=graphics_writes();assert(!memcmp(witness,pixels,n*4));free(witness);
    printf("Moros UHD selection writes: partial=%llu full=%llu\n",(unsigned long long)partial,(unsigned long long)full);
    assert(partial>0&&partial<full/3);
    d.moros.view=MV_SETTINGS;moros_ui_key(&d.moros,MK_DOWN,d.w,d.h,0,0);draw_desktop(&b,&d);
    f=fopen("moros-native-4k-settings.ppm","wb");assert(f);
    fprintf(f,"P6\n3840 2160\n255\n");
    for(unsigned long i=0;i<n;i++){uint32_t v=pixels[i];fputc((v>>16)&255,f);fputc((v>>8)&255,f);fputc(v&255,f);}
    assert(!fclose(f));free(pixels);return 0;
}
