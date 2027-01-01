// SPDX-License-Identifier: BSD-2-Clause-Patent
// Declarations adapted from macOS-DroidVM via Snapdragon-Hackintosh
// tools/stage1-kc/native-display/IOMobileFramebufferABI.h. Only the
// IOMobileFramebuffer prefix through get_block is needed. All 62 slots
// match the 26C5035r family used here. The adapter emits the inherited
// declarations on IOMobileFramebufferLegacy and Clang checks the layout.
#pragma once
#include <IOKit/IOService.h>
#include <IOKit/IOMemoryDescriptor.h>
struct DisplayArea;
struct IOMFBGammaTable;
struct IOMFBKernelTestsArguments;
struct IOMFBNotifyRequest;
struct IOMFBNotifyRequestArgs;
struct IOMFBSwapRec;
struct IOMobileFramebufferUserClient;
struct UpstreamHeader;
enum DisplayColorRemapMode : uint32_t;
enum IOMFB_NotificationType : uint32_t;

class IOMobileFramebuffer : public IOService {
    OSDeclareAbstractStructors(IOMobileFramebuffer)
public:
    virtual void has_multiple_dcp(bool*, bool*);
    virtual IOReturn get_dcp_rolename(char*, unsigned int);
    virtual bool supports_write_debug_info();
    virtual IOReturn swapping_client_did_start(IOMobileFramebufferUserClient*) = 0;
    virtual IOReturn swapping_client_will_stop(IOMobileFramebufferUserClient*) = 0;
    virtual IOReturn first_client_open() = 0;
    virtual IOReturn last_client_close();
    virtual IOReturn rotate_surface(unsigned int, unsigned int, unsigned int) = 0;
    virtual IOReturn default_fb_surface(unsigned int, unsigned int) = 0;
    virtual IOReturn get_framebuffer_id() = 0;
    virtual IOReturn swap_wait(IOMobileFramebufferUserClient*, unsigned int, unsigned int, unsigned int) = 0;
    virtual IOReturn swap_start(unsigned int*, IOUserClient*) = 0;
    virtual IOReturn swap_submit(IOMFBSwapRec*, IOUserClient*, unsigned int*) = 0;
    virtual IOReturn swap_signal(unsigned int, unsigned int) = 0;
    virtual IOReturn set_debug_flags(unsigned int, unsigned int, unsigned int*) = 0;
    virtual IOReturn set_flags(unsigned int, unsigned int, unsigned int*) = 0;
    virtual IOReturn wait_for_start_complete() = 0;
    virtual IOReturn set_display_device(unsigned int) = 0;
    virtual bool is_main_display() const = 0;
    virtual IOReturn set_digital_out_mode(unsigned int, unsigned int) = 0;
    virtual IOReturn get_digital_out_state(unsigned int*) = 0;
    virtual IOReturn set_canvas_size(unsigned int, unsigned int) = 0;
    virtual IOReturn get_dot_pitch(unsigned int*) = 0;
    virtual IOReturn get_dot_pitch_float(float*);
    virtual IOReturn get_display_area(DisplayArea*) = 0;
    virtual IOReturn get_HDCP_downstream_state(UpstreamHeader*) = 0;
    virtual IOReturn hdcp_send_request(unsigned char const*, unsigned long, IOMFBNotifyRequestArgs*) = 0;
    virtual IOReturn hdcp_get_reply(IOMemoryMap*, unsigned long*) = 0;
    virtual IOReturn hdcp_client_will_stop(IOMobileFramebufferUserClient*) = 0;
    virtual IOReturn get_protection_options(unsigned long long*) = 0;
    virtual IOReturn set_tvout_mode(unsigned int) = 0;
    virtual IOReturn set_tvout_signaltype(unsigned int) = 0;
    virtual IOReturn set_wss_info(unsigned int, unsigned int) = 0;
    virtual IOReturn set_content_flags(unsigned int) = 0;
    virtual IOReturn get_gamma_table(IOMFBGammaTable*) = 0;
    virtual IOReturn set_gamma_table(IOMFBGammaTable*) = 0;
    virtual IOReturn get_matrix(unsigned int, unsigned long long (*) [3][3]) const = 0;
    virtual IOReturn set_matrix(unsigned int, unsigned long long const (*) [3][3]) = 0;
    virtual IOReturn set_contrast(float*) = 0;
    virtual IOReturn set_white_on_black_mode(unsigned int) = 0;
    virtual IOReturn set_color_remap_mode(DisplayColorRemapMode) = 0;
    virtual IOReturn get_color_remap_mode(DisplayColorRemapMode*) const = 0;
    virtual IOReturn setBrightnessCorrection(unsigned int) = 0;
    virtual IOReturn add_notification(IOMFB_NotificationType, IOMFBNotifyRequest*, IOMFBNotifyRequestArgs*) = 0;
    virtual IOReturn remove_notification(IOMFB_NotificationType, IOMFBNotifyRequest*) = 0;
    virtual IOReturn set_notify_tag_mask(IOMFB_NotificationType, IOMFBNotifyRequest*, unsigned int) = 0;
    virtual IOReturn set_notify_tag_mask_gated(IOMFB_NotificationType, IOMFBNotifyRequest*, unsigned int) = 0;
    virtual IOReturn resend_notify_tag_mask_gated();
    virtual IOReturn supported_frame_info(unsigned int, unsigned int*, char (*) [64], unsigned int*) = 0;
    virtual IOReturn crc_notify(unsigned int, unsigned int, unsigned int) = 0;
    virtual IOReturn powerstate_notify(bool, bool) = 0;
    virtual IOReturn enable_stats(unsigned int) = 0;
    virtual IOReturn swap_cancel(unsigned int) = 0;
    virtual IOReturn swap_cancel_all(unsigned long long) = 0;
    virtual IOReturn swap_cancel_all_get_current(unsigned int*) = 0;
    virtual IOReturn swap_get_current(unsigned int*) = 0;
    virtual IOReturn surface_is_replaceable(unsigned int, bool*) = 0;
    virtual IOReturn kernel_tests(IOMFBKernelTestsArguments*) = 0;
    virtual IOReturn splc_set_brightness(unsigned int) = 0;
    virtual IOReturn splc_get_brightness(unsigned int*) = 0;
    virtual IOReturn set_block(task*, unsigned int, unsigned int, unsigned long long const*, unsigned int, unsigned char const*, unsigned long) = 0;
    virtual IOReturn get_block(task*, unsigned int, unsigned int, unsigned long long const*, unsigned int, unsigned char*, unsigned long) const = 0;
};
static_assert(sizeof(IOMobileFramebuffer)==sizeof(IOService));
