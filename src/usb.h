// a USB stick (mass storage, bulk only, full speed) on the console's own controller (OHCI), without interrupts: the caller asks how it goes.
int usb_init(int again); // again = 0 starts over. One short move per call: 0 = go on, 1 = ready, < 0 = the step that failed
int usb_go(int write, unsigned lba, int n, unsigned char *b); // n sectors of 512, b aligned to 32: straight between the stick and memory, at most USB_MAX. 0 = busy
int usb_done(void); // 0 = on its way, 1 = done, -1 = failed: usb_init(0) again
int usb_wait(int write, unsigned lba, int n, unsigned char *b); // both, with patience for a slow stick. 1 = done
#define USB_MAX 16
typedef struct { unsigned step, port, id, ep, sectors, fails, last, sense; } usb_info; // vendor << 16 | product; in << 8 | out; what the last failure was
extern usb_info usb;
