
static unsigned char jpg[65516]={0xff,0xd8};
static const char *host=AP_HOST,*marker="1";
static int call(enum route route,const char *q,size_t n){
    httpd_req_t r={.user_ctx=(void *)(intptr_t)route,.host=host,.marker=marker,.query=q,
                   .content_len=n,.body=jpg};
    code=200;
    esp_err_t rc=api(&r);
    assert((code==200)==(rc==ESP_OK));
    return code;
}
int main(void){
    memset(storage,255,sizeof(storage));
    muse_gallery_start();
    assert(call(STATE,"",0)==403);
    online=true;remain=600;
    host="other";assert(call(STATE,"",0)==403);host=AP_HOST;
    marker="";assert(call(STATE,"",0)==403);marker="1";
    assert(call(STATE,"",0)==200 && strstr(response,"\"available\":16777215"));
    assert(call(CONTROL,"B19",0)==409);
    assert(call(CONTROL,"B88",0)==200 && brightness==88);
    assert(call(CONTROL,"M1",0)==200 && sound==0);
    assert(call(CONTROL,"R3601",0)==409);
    assert(call(CONTROL,"R10",0)==200 && muse_gallery_carousel()==10);
    assert(call(CONTROL,"D1",0)==409);
    assert(call(ADD,"0,00000000",64)==400);
    assert(call(ADD,"25,00000000",64)==400);
    assert(call(ADD,"24,00",64)==400);
    assert(call(ADD,"1,00000000",65517)==413);
    assert(call(ADD,"1,00000000",64)==400);
    jpg[65514]=255;jpg[65515]=217;
    char ref[32];
    uint32_t crc=muse_gallery_crc16(jpg,sizeof(jpg));
    snprintf(ref,sizeof(ref),"24,%08x",(unsigned)crc);
    ble_busy=true;assert(call(ADD,ref,sizeof(jpg))==409);ble_busy=false;
    assert(call(ADD,ref,sizeof(jpg))==200 && !muse_gallery_active());
    assert(call(ADD,ref,sizeof(jpg))==409);
    assert(!muse_gallery_add_jpeg(24,jpg,sizeof(jpg)));
    assert(call(IMAGE,ref,0)==200 && !memcmp(response,jpg,sizeof(jpg)));
    assert(call(REMOVE,ref,0)==409); // last image
    assert(call(CONTROL,"S24",0)==200 && muse_gallery_current_slot()==24);
    for(int i=1;i<24;i++)assert(muse_gallery_add_jpeg(i,jpg,sizeof(jpg)));
    assert(call(STATE,"",0)==200 && strstr(response,"\"id\":24"));
    assert(call(REMOVE,ref,0)==409); // active
    assert(call(CONTROL,"S1",0)==200);
    assert(call(REMOVE,"24,00000000",0)==409); // stale
    assert(call(REMOVE,ref,0)==200 && !muse_gallery_slot_has(24));
    stop=true;assert(call(CONTROL,"S1",0)==403);
    // Real baseline header checker, before the substituted ROM decode.
    uint8_t b[64]={255,216,255,192,0,17,8,1,210,1,210,3,1,34,0,2,17,1,3,17,1,
                   255,218,0,12,3,[62]=255,[63]=217};
    assert(jpeg_header(b,64));b[3]=194;assert(!jpeg_header(b,64));
    puts("PASS gallery storage, controls, HTTP handlers, lifecycle guards and JPEG header");
}
