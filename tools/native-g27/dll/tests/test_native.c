#define _GNU_SOURCE
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

/* Exercise the real native adapter with fake Windows APIs and a real
 * thread-safe virtual USB core. Nothing reaches a physical joystick. */
#include "../sdl2_proxy_native.c"

static uint8_t *test_image;
static uint8_t *guest_memory;
static int motor_updates, motor_runs, motor_stops, motor_fail_stop, motor_fail_run, motor_closed, motor_destroyed;
static const char *fake_marker_text;
static int report_fallback_test;
static int pressed_button=-1;
static char report_written_text[256];

WIN_ABI gt6_handle GetModuleHandleA(const char* name)
{ (void)name; return test_image; }
WIN_ABI gt6_handle LoadLibraryA(const char* name)
{ (void)name; return 0; }
WIN_ABI void* GetProcAddress(gt6_handle dll, const char* name)
{ (void)dll; (void)name; return NULL; }
WIN_ABI uint32_t GetModuleFileNameA(gt6_handle dll, char *out, uint32_t size)
{
    (void)dll;
    if (!report_fallback_test) return 0;
    const char *path="C:\\Games\\GT6Recomp.exe";
    const size_t n=strlen(path);
    if (n+1>size) return 0;
    memcpy(out,path,n+1);
    return (uint32_t)n;
}
WIN_ABI uint32_t GetTempPathA(uint32_t size,char *out)
{
    const char *path="C:\\Temp\\";
    const size_t n=strlen(path);
    if (n+1>size) return (uint32_t)n+1;
    memcpy(out,path,n+1);
    return (uint32_t)n;
}
WIN_ABI gt6_handle CreateFileA(const char* name, uint32_t access,
    uint32_t share, void* sec, uint32_t create, uint32_t attrs, gt6_handle templ)
{ (void)share;(void)sec;(void)create;(void)attrs;(void)templ;
  if (report_fallback_test && access==GENERIC_WRITE)
      return strstr(name,"C:\\Temp\\")==(const char*)name ?
          (gt6_handle)(uintptr_t)2 : (gt6_handle)(uintptr_t)-1;
  return fake_marker_text ? (gt6_handle)(uintptr_t)1 : (gt6_handle)(uintptr_t)-1; }
WIN_ABI int ReadFile(gt6_handle file, void* data, uint32_t size,
                    uint32_t* read_count, void* overlapped)
{ (void)file;(void)overlapped;
  if (!fake_marker_text) return 0;
  size_t length=strlen(fake_marker_text);
  if (length>size) length=size;
  memcpy(data,fake_marker_text,length);
  *read_count=(uint32_t)length;
  return 1; }
WIN_ABI int WriteFile(gt6_handle file, const void* data, uint32_t n,
     uint32_t* written, void* overlapped)
{
    (void)overlapped;
    if (!report_fallback_test || (uintptr_t)file!=2 ||
        n>=sizeof report_written_text) return 0;
    memcpy(report_written_text,data,n);
    report_written_text[n]=0;
    *written=n;
    return 1;
}
WIN_ABI int CloseHandle(gt6_handle file)
{ (void)file;return 1; }
WIN_ABI gt6_handle CreateThread(void* sec,uintptr_t size,
   uint32_t (WIN_ABI* entry)(void*),void* data,uint32_t flags,uint32_t* id)
{ (void)sec;(void)size;(void)entry;(void)data;(void)flags;(void)id;return 0; }
WIN_ABI void Sleep(uint32_t ms)
{ (void)ms; }
WIN_ABI uint32_t GetFileAttributesA(const char* path)
{ (void)path;return 0xffffffffu; }
WIN_ABI uint64_t GetTickCount64(void)
{ return 1234567u; }
WIN_ABI uintptr_t VirtualQuery(const void* address,gt6_mbi* info,uintptr_t size)
{
    if (size!=sizeof(*info)) return 0;
    uintptr_t addr=(uintptr_t)address;
    uintptr_t image=(uintptr_t)test_image;
    uintptr_t guest=(uintptr_t)guest_memory;
    memset(info,0,sizeof(*info));
    if (addr>=image && addr<image+EXPECTED_IMAGE_SIZE) {
        info->base_address=test_image;
        info->region_size=EXPECTED_IMAGE_SIZE;
    } else if (addr>=guest && addr<guest+0x10000) {
        info->base_address=guest_memory;
        info->region_size=0x10000;
    } else return 0;
    info->state=MEM_COMMIT;
    info->protect=4;
    return sizeof(*info);
}

static WIN_ABI int64_t pretend_original_event(void* ctx)
{ (void)ctx;return 0x54321; }
static WIN_ABI int mock_num_buttons(void *joy)
{ (void)joy; return 23; }
static WIN_ABI uint8_t mock_button(void *joy,int index)
{ (void)joy; return index==pressed_button; }

static WIN_ABI int update_effect(void* haptic,int id,void* effect)
{
    (void)haptic;(void)id;
    const uint8_t *bytes=(const uint8_t*)effect;
    assert(bytes[0]==1 && bytes[4]==3 && bytes[8]==1);
    assert((bytes[20]==250 && bytes[21]==0 && bytes[22]==0 && bytes[23]==0) ||
           (bytes[20]==255 && bytes[21]==255 && bytes[22]==255 && bytes[23]==255));
    motor_updates++;
    return 0;
}
static WIN_ABI int run_effect(void* haptic,int id,uint32_t times)
{ (void)haptic;(void)id;assert(times==1);motor_runs++;return motor_fail_run?-1:0; }
static WIN_ABI void destroy_effect(void *haptic,int id)
{ (void)haptic;(void)id;motor_destroyed++; }
static WIN_ABI void close_effect_device(void *haptic)
{ (void)haptic;motor_closed++; }
static WIN_ABI int stop_effect(void* haptic,int id)
{ (void)haptic;(void)id;motor_stops++;return motor_fail_stop?-1:0; }

static void prepare_fake_table(void)
{
    lv2_fn* table=(lv2_fn*)(void*)(test_image+RVA_HANDLERS);
    for (unsigned i=0;i<12;i++) {
        table[g_nums[i]]=(lv2_fn)(void*)(test_image+
             (g_nums[i]==540 ? 0x05E887F0u : 0x05E90420u));
    }
}

int main(void)
{
    g_sdl.button=mock_button;
    g_sdl.num_buttons=mock_num_buttons;
    Gt6G29RawInput raw={0};
    pressed_button=4;
    sample_g29_buttons(&raw);
    assert(raw.g27_buttons==GT6_G27_R1);
    raw.g27_buttons=0; pressed_button=5;
    sample_g29_buttons(&raw);
    assert(raw.g27_buttons==GT6_G27_L1);
    raw.g27_buttons=0; pressed_button=6;
    sample_g29_buttons(&raw);
    assert(raw.g27_buttons==GT6_G27_R2);
    raw.g27_buttons=0; pressed_button=7;
    sample_g29_buttons(&raw);
    assert(raw.g27_buttons==GT6_G27_L2);
    raw.g27_buttons=0; pressed_button=15;
    sample_g29_buttons(&raw);
    assert(raw.gear==4 && !raw.reverse);
    report_fallback_test=1;
    report_buf rb={{0},0};
    append_text(&rb,"NATIVE LOG BOOT\r\n");
    assert(save_report_named((const uint8_t*)(uintptr_t)1,&rb,
                             "GT6-G27-BOOT.txt"));
    assert(!strcmp(report_written_text,"NATIVE LOG BOOT\r\n"));
    report_fallback_test=0;
    test_image=mmap(NULL,EXPECTED_IMAGE_SIZE,PROT_READ|PROT_WRITE,
                    MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    assert(test_image!=MAP_FAILED);
    guest_memory=calloc(1,0x10000);
    assert(guest_memory);
    g_guest_base=(uintptr_t)guest_memory-0x10000u;
    prepare_fake_table();
    assert(install_handlers(test_image)==1);
    lv2_fn* table=(lv2_fn*)(void*)(test_image+RVA_HANDLERS);
    for (unsigned i=0;i<12;i++) assert(table[g_nums[i]]==g_hook_fns[i]);

    /* Original (non-virtual) #540 is passed through unchanged. */
    g_callbacks[8]=pretend_original_event;
    uint64_t regs[32]={0};
    regs[3]=0xbeef;
    assert(table[540](regs)==0x54321);

    g_usb=gt6_usb_sync_create_with_guest_io(UINT32_MAX,NULL,
              native_guest_read,native_guest_write);
    assert(g_usb);
    gt6_usb_sync_set_connected(g_usb,1);
    g_ready=1;
    regs[3]=0x10000;  /* valid effective address relative to guest base */
    assert(table[530](regs)==0);
    assert(guest_memory[0]==(uint8_t)(GT6_LV2_USB_HANDLE>>24));
    assert(guest_memory[3]==(uint8_t)GT6_LV2_USB_HANDLE);
    assert(g_calls[0]==1);
    gt6_usb_sync_destroy(g_usb);g_usb=NULL;

    /* Reject wrong build/table pointers without touching any slot. */
    prepare_fake_table();
    table[559]=(lv2_fn)pretend_original_event;
    assert(install_handlers(test_image)==0);
    assert(table[530]!=(lv2_fn)g_hook_fns[0]);

    g_haptic=(void*)0x111;
    g_effect_id=0;
    g_sdl.haptic_update=update_effect;
    g_sdl.haptic_run=run_effect;
    g_sdl.haptic_stop=stop_effect;
    g_sdl.haptic_destroy=destroy_effect;
    g_sdl.haptic_close=close_effect_device;
    assert(motor_send(NULL,16385,250)==-1);
    assert(motor_send(NULL,5000,1001)==-1);
    assert(motor_updates==0 && motor_runs==0);
    assert(motor_send(NULL,16000,250)==0);
    assert(motor_updates==1 && motor_runs==1);
    motor_stop(NULL);
    assert(motor_stops==1);
    motor_stop(NULL);
    assert(motor_stops==1); /* No redundant SDL STOP after a successful stop. */
    assert(motor_send(NULL,32767,GT6_PUMP_INFINITE_MS)==0);
    assert(motor_updates==2 && motor_runs==2);
    assert(motor_send(NULL,-32767,GT6_PUMP_INFINITE_MS)==0);
    assert(motor_updates==3 && motor_runs==2); /* Update but no restart. */
    motor_stop(NULL);
    motor_fail_run=1;
    assert(motor_send(NULL,1234,GT6_PUMP_INFINITE_MS)==-1);
    assert(!g_effect_running && motor_stops==3);
    motor_fail_run=0;
    assert(motor_send(NULL,1234,GT6_PUMP_INFINITE_MS)==0);
    motor_fail_stop=1;
    motor_stop(NULL);
    assert(!g_haptic && g_effect_id==-1 && motor_closed==1 && motor_destroyed==1);
    assert(g_pump.faulted && g_motor_stop_errors==1);
    uint32_t gain=0;
    int invert=0;
    fake_marker_text="";
    assert(marker_gain_percent("marker",&gain,&invert) && gain==50 && !invert);
    fake_marker_text="-100\r\n";
    assert(marker_gain_percent("marker",&gain,&invert) && gain==100 && invert);
    fake_marker_text="101";
    assert(!marker_gain_percent("marker",&gain,&invert));
    munmap(test_image,EXPECTED_IMAGE_SIZE);
    free(guest_memory);
    puts("PASS: native table hook/fail closed, nonvirtual fallback, guest memory, motor limits");
    return 0;
}
