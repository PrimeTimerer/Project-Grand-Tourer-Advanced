/* SPDX-License-Identifier: MIT */
#include "../vusb_g27.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void descriptor_test(void)
{
    uint8_t buf[256] = { 0 };
    size_t got = 99;
    assert(gt6_vusb_g27_descriptor(1, 0, buf, sizeof buf, &got) == GT6_USB_OK);
    assert(got == 18);
    assert(buf[0] == 18 && buf[1] == 1 && buf[7] == 16);
    assert(buf[8] == 0x6d && buf[9] == 0x04 && buf[10] == 0x9b && buf[11] == 0xc2);
    assert(gt6_vusb_g27_descriptor(2, 0, buf, sizeof buf, &got) == GT6_USB_OK);
    assert(got == 41 && buf[2] == 41 && buf[4] == 1);
    assert(buf[24] == 0x22 && buf[25] == 133 && buf[26] == 0);
    assert(buf[28] == 5 && buf[29] == 0x81 && buf[35] == 5 && buf[36] == 1);
    assert(gt6_vusb_g27_descriptor(0x21, 0, buf, sizeof buf, &got) == GT6_USB_OK);
    assert(got == 9 && buf[0] == 9 && buf[1] == 0x21);
    assert(gt6_vusb_g27_descriptor(0x22, 0, buf, sizeof buf, &got) == GT6_USB_OK);
    assert(got == 133); /* The native-mode G27 advertises 133 report bytes. */
    assert(buf[got - 1] == 0xc0 && buf[got - 2] == 0xc0);
    /* Validate HID item framing, not just size. The native G27 really sends
     * 11-byte inputs despite this older, compatibility-form 7-byte HID
     * report descriptor (GIMX observed that PS3 does not request it). */
    size_t input_bits = 0, output_bits = 0;
    unsigned report_size = 0, report_count = 0;
    for (size_t i = 0; i < got;) {
        const unsigned prefix = buf[i++];
        if (prefix == 0xfe) {
            assert(i + 2 <= got);
            const size_t n = buf[i++];
            ++i; /* long item tag */
            assert(i + n <= got);
            i += n;
            continue;
        }
        const unsigned size_field = prefix & 3u;
        const size_t n = size_field == 3 ? 4 : size_field;
        assert(i + n <= got);
        unsigned value = 0;
        for (size_t j = 0; j < n; ++j) value |= (unsigned)buf[i + j] << (8u * j);
        i += n;
        const unsigned kind = (prefix >> 2) & 3u;
        const unsigned tag = prefix >> 4;
        if (kind == 1 && tag == 7) report_size = value;
        if (kind == 1 && tag == 9) report_count = value;
        if (kind == 0 && tag == 8) input_bits += report_count * report_size;
        if (kind == 0 && tag == 9) output_bits += report_count * report_size;
    }
    assert(input_bits == 56 && output_bits == 56);
    assert(gt6_vusb_g27_descriptor(3, 2, buf, sizeof buf, &got) == GT6_USB_OK);
    assert(got == 34 && buf[0] == 34 && buf[2] == 'G' && buf[4] == '2');
    assert(gt6_vusb_g27_descriptor(3, 0, buf, 2, &got) == GT6_USB_OK);
    assert(got == 2 && buf[0] == 4 && buf[1] == 3);
    assert(gt6_vusb_g27_descriptor(1, 0, buf, 8, &got) == GT6_USB_OK);
    assert(got == 8); /* USB GET_DESCRIPTOR allows short first reads. */
    assert(gt6_vusb_g27_descriptor(0xff, 0, buf, 8, &got) == GT6_USB_UNSUPPORTED);
    assert(got == 0);
}

static void input_report_test(void)
{
    Gt6VirtualG27 d;
    gt6_vusb_g27_init(&d);
    uint8_t b[16] = { 0 };
    size_t n = 0;
    assert(gt6_vusb_g27_interrupt_in(&d, GT6_G27_EP_IN, b, sizeof b, &n) == GT6_USB_OK);
    assert(n == 11);
    const uint8_t neutral[11] = { 8, 0, 0, 0, 0x80, 0xff, 0xff, 0xff, 0x80, 0x80, 0x9e };
    assert(!memcmp(neutral, b, sizeof neutral));

    Gt6G27Input in = d.input;
    in.steering = 0x3fff;
    in.throttle = 255;
    in.brake = 128;
    in.clutch = 64;
    in.hat = 6; /* West */
    in.gear = 4;
    in.reverse = 1;
    in.buttons = GT6_G27_CROSS | GT6_G27_TRIANGLE |
                 GT6_G27_R1 | GT6_G27_L2 | GT6_G27_R4 |
                 GT6_G27_R5 | GT6_G27_L4 | GT6_G27_L5 |
                 GT6_G27_STICK_DOWN;
    gt6_vusb_g27_set_input(&d, &in);
    assert(gt6_vusb_g27_interrupt_in(&d, GT6_G27_EP_IN, b, sizeof b, &n) == GT6_USB_OK);
    assert(n == 11);
    assert(b[0] == (6 | 0x10 | 0x80));
    assert(b[1] == (1 | 8));
    assert(b[2] == ((1 << 3) | 0xc0));
    assert(b[3] == 0xff && b[4] == 0xff);
    assert(b[5] == 0 && b[6] == 127 && b[7] == 191);
    assert(b[10] == (0x9e | 0x40 | 1));

    /* STICK_DOWN alone sets bit 6 (0x40) and must NOT set bit 0 (0x01 = Reverse). */
    in.reverse = 0;
    in.gear = 0;
    in.buttons = GT6_G27_STICK_DOWN;
    gt6_vusb_g27_set_input(&d, &in);
    assert(gt6_vusb_g27_interrupt_in(&d, GT6_G27_EP_IN, b, sizeof b, &n) == GT6_USB_OK);
    assert(b[10] == (0x9e | 0x40));
    assert((b[10] & 0x01) == 0);

    /* Endpoint extrema alone hid the original 6-bit packing bug.
     * Decode each steer value as the G27 driver's 14-bit LE field. */
    in.buttons=0;
    for (unsigned i=0;i<16384;++i) {
        in.steering=(uint16_t)i;
        gt6_vusb_g27_set_input(&d,&in);
        assert(gt6_vusb_g27_interrupt_in(&d,GT6_G27_EP_IN,b,sizeof b,&n)==GT6_USB_OK);
        const unsigned wire=(b[3] | ((unsigned)b[4]<<8))>>2;
        assert(wire==i && (b[3]&3)==0);
    }
    in.steering=0x2345;
    in.buttons=GT6_G27_L4;
    gt6_vusb_g27_set_input(&d,&in);
    assert(gt6_vusb_g27_interrupt_in(&d,GT6_G27_EP_IN,b,sizeof b,&n)==GT6_USB_OK);
    assert((b[3]&3)==1 && ((b[3]|((unsigned)b[4]<<8))>>2)==0x2345);
    in.buttons=GT6_G27_L5;
    gt6_vusb_g27_set_input(&d,&in);
    assert(gt6_vusb_g27_interrupt_in(&d,GT6_G27_EP_IN,b,sizeof b,&n)==GT6_USB_OK);
    assert((b[3]&3)==2 && ((b[3]|((unsigned)b[4]<<8))>>2)==0x2345);

    in.hat = 200;
    in.gear = 10;
    in.steering = 65535;
    gt6_vusb_g27_set_input(&d, &in);
    assert(d.input.hat == 8 && d.input.gear == 0 && d.input.steering == 16383);

    b[0] = 0xaa;
    assert(gt6_vusb_g27_interrupt_in(&d, GT6_G27_EP_IN, b, 0, &n) == GT6_USB_OK);
    assert(n == 0 && b[0] == 0xaa);
    assert(gt6_vusb_g27_interrupt_in(&d, GT6_G27_EP_OUT, b, sizeof b, &n) == GT6_USB_UNSUPPORTED);
    assert(n == 0);
}

static void control_and_ffb_test(void)
{
    Gt6VirtualG27 d;
    gt6_vusb_g27_init(&d);
    uint8_t buf[32] = { 0 };
    size_t n = 0;

    assert(gt6_vusb_g27_control(&d, 0x80, 6, 0x0100, 0, buf, 8, &n, 0) == GT6_USB_OK);
    assert(n == 8 && buf[8] == 0); /* device descriptor probe */
    assert(gt6_vusb_g27_control(&d, 0x00, 9, 1, 0, NULL, 0, &n, 0) == GT6_USB_OK);
    assert(d.configuration == 1 && n == 0);
    assert(gt6_vusb_g27_control(&d, 0x80, 8, 0, 0, buf, 8, &n, 0) == GT6_USB_OK);
    assert(n == 1 && buf[0] == 1);
    assert(gt6_vusb_g27_control(&d, 0x00, 9, 2, 0, NULL, 0, &n, 0) == GT6_USB_UNSUPPORTED);
    assert(d.configuration == 1);
    assert(gt6_vusb_g27_control(&d,0x01,11,0,0,NULL,0,&n,0)==GT6_USB_OK);
    assert(gt6_vusb_g27_control(&d,0x01,11,1,0,NULL,0,&n,0)==GT6_USB_UNSUPPORTED);
    assert(gt6_vusb_g27_control(&d,0x81,10,0,0,buf,sizeof buf,&n,0)==GT6_USB_OK);
    assert(n==1 && buf[0]==0);
    assert(gt6_vusb_g27_control(&d, 0x21, 10, 0x2500, 0, NULL, 0, &n, 0) == GT6_USB_OK);
    assert(d.idle == 0x25);
    assert(gt6_vusb_g27_control(&d, 0xa1, 2, 0, 0, buf, 8, &n, 0) == GT6_USB_OK);
    assert(n == 1 && buf[0] == 0x25);

    /* A guest USB HID Set_Report request reaches the same FFB decoder. */
    const uint8_t report[7] = { 0x11, 0, 0, 0, 0, 0, 0 };
    memcpy(buf, report, 7);
    assert(gt6_vusb_g27_control(&d, 0x21, 9, 0x0200, 0, buf, 7, &n, 100) == GT6_USB_OK);
    assert(n == 7);
    assert(gt6_ffb_force(&d.ffb, 0.f, 0.f, 100) == 0.f); /* disabled by default */
    gt6_ffb_enable(&d.ffb, 1);
    assert(gt6_ffb_force(&d.ffb, 0.f, 0.f, 101) == 0.f); /* requires fresh report */
    assert(gt6_vusb_g27_interrupt_out(&d, GT6_G27_EP_OUT, report, 7, 102) == GT6_USB_OK);
    assert(gt6_ffb_force(&d.ffb, 0.f, 0.f, 103) > .19f);
    assert(gt6_vusb_g27_interrupt_out(&d, 0x82, report, 7, 104) == GT6_USB_UNSUPPORTED);
    assert(gt6_vusb_g27_interrupt_out(&d, GT6_G27_EP_OUT, report, 3, 104) == GT6_USB_BAD_LENGTH);

    /* Larger native HID reports contain one Classic command and padding. */
    const uint8_t padded[16]={0x11,0x08,255,0,0,0,0,0};
    assert(gt6_vusb_g27_interrupt_out(&d,GT6_G27_EP_OUT,padded,16,105)==GT6_USB_OK);
    assert(gt6_ffb_force(&d.ffb,0,0,105)<0.f);
    const uint8_t two[16]={0x11,0x08,255,0,0,0,0,0,
                           0x13,0,0,0,0,0,0,0};
    assert(gt6_vusb_g27_interrupt_out(&d,GT6_G27_EP_OUT,two,16,106)==GT6_USB_OK);
    assert(gt6_ffb_force(&d.ffb,0,0,106)<0.f); /* tail is not a STOP */
    const uint8_t padded_stop[8]={0x13,0,0,0,0,0,0,0};
    assert(gt6_vusb_g27_interrupt_out(&d,GT6_G27_EP_OUT,padded_stop,8,107)==GT6_USB_OK);
    assert(gt6_ffb_force(&d.ffb,0,0,107)==0.f);
    assert(gt6_vusb_g27_interrupt_out(&d,GT6_G27_EP_OUT,report,7,108)==GT6_USB_OK);
    assert(gt6_ffb_force(&d.ffb,0,0,108)>0.f);
    assert(gt6_vusb_g27_control(&d,0,9,0,0,NULL,0,&n,109)==GT6_USB_OK);
    assert(d.configuration==0 && gt6_ffb_force(&d.ffb,0,0,109)==0.f);

    /* Extended commands configure the virtual rotation. At +/-100 degrees
     * a physical 900-degree wheel reaches full virtual 200-degree lock. */
    const uint8_t range200[7]={0xf8,0x02,0,0,0,0,0};
    const uint8_t range900[7]={0xf8,0x03,0,0,0,0,0};
    const uint8_t range540[7]={0xf8,0x81,0x1c,0x02,0,0,0};
    const uint8_t invalid_range[7]={0xf8,0x81,0,0,0,0,0};
    Gt6G27Input in=d.input;
    in.steering=10013; /* slightly beyond +100 degrees */
    gt6_vusb_g27_set_input(&d,&in);
    assert(gt6_vusb_g27_interrupt_out(&d,1,range200,7,110)==GT6_USB_OK);
    assert(d.wheel_range_deg==200 && gt6_vusb_g27_range_scale(&d)==4.5f);
    assert(gt6_vusb_g27_interrupt_in(&d,0x81,buf,sizeof buf,&n)==GT6_USB_OK);
    assert(buf[3]==0xfc && buf[4]==0xff && !(buf[10]&0x80));
    assert(gt6_vusb_g27_interrupt_out(&d,1,range540,7,110)==GT6_USB_OK);
    assert(d.wheel_range_deg==540);
    assert(gt6_vusb_g27_interrupt_out(&d,1,invalid_range,7,110)==GT6_USB_OK);
    assert(d.wheel_range_deg==540);
    assert(gt6_vusb_g27_interrupt_out(&d,1,range900,7,110)==GT6_USB_OK);
    assert(gt6_vusb_g27_interrupt_in(&d,0x81,buf,sizeof buf,&n)==GT6_USB_OK);
    assert(((buf[3]|((unsigned)buf[4]<<8))>>2)==10013 && (buf[10]&0x80));

    gt6_ffb_enable(&d.ffb,1);
    const uint8_t empty[8] = { 0,0x11,0,0,0,0,0,0 };
    assert(gt6_vusb_g27_interrupt_out(&d, GT6_G27_EP_OUT, empty, 8, 110) == GT6_USB_OK);
    assert(gt6_ffb_force(&d.ffb,0,0,110)==0.f);
    const uint8_t stop[8] = { 0x13, 0, 0, 0, 0, 0, 0, 0 };
    assert(gt6_vusb_g27_interrupt_out(&d, GT6_G27_EP_OUT, stop, 8, 110) == GT6_USB_OK);
    assert(gt6_ffb_force(&d.ffb, 0.f, 0.f, 110) == 0.f);
    assert(gt6_vusb_g27_control(&d, 0xa1, 1, 0x0100, 0, buf, sizeof buf, &n, 111) == GT6_USB_OK);
    assert(n == 11 && buf[0] == 8); /* HID Get_Report(input) */
    /* GT6 liblgff 145-byte shifter calibration GET_REPORT(FEATURE) (#89). */
    uint8_t calib[GT6_G27_FEATURE_CALIB_LEN];
    memset(calib, 0x55, sizeof calib);
    assert(gt6_vusb_g27_control(&d, 0xa1, 1, 0x0300, 0, calib, sizeof calib, &n, 112) == GT6_USB_OK);
    assert(n == GT6_G27_FEATURE_CALIB_LEN);
    assert(calib[0x10] == 0x00 && calib[0x1A] == 0xFF && calib[0x1B] == 0x00 && calib[0x11] == 0xFF);
    /* Short or unknown feature report probes remain unsupported (STALL). */
    assert(gt6_vusb_g27_control(&d, 0xa1, 1, 0x0300, 0, buf, 2, &n, 113) == GT6_USB_UNSUPPORTED && n == 0);
    assert(gt6_vusb_g27_control(&d, 0xa1, 1, 0x0301, 0, calib, sizeof calib, &n, 114) == GT6_USB_UNSUPPORTED && n == 0);
    assert(gt6_vusb_g27_control(&d, 0xff, 9, 0, 0, buf, 7, &n, 120) == GT6_USB_UNSUPPORTED);
    assert(n == 0);
}

int main(void)
{
    descriptor_test();
    input_report_test();
    control_and_ffb_test();
    puts("Virtual G27 USB: all tests passed");
    return 0;
}
