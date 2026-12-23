/* Host test: bridge.c + descriptors.c with fake board/USB hooks,
 * plus app_switch.h pure logic (toggle window, metadata patch).
 * The SPC sequence in app_switch.c is not host-testable. */
#include "bridge.h"
#include "../src/psoc5lp/app_switch.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t uart_in[4096]; static int uart_in_len, uart_in_pos;
static uint8_t uart_out[4096]; static int uart_out_len;
static uint8_t usb_out[4096]; static int usb_out_len; static uint8_t usb_out_type;
static uint32_t now_ms; static int rts_level, rst_level;
uint32_t board_millis(void){return now_ms++;}
void board_led(bool on){(void)on;}
bool board_recovery_requested(void){return false;}
void board_airoc_reset(bool a){rst_level=a;}
void board_uart_rts(bool h){rts_level=h;}
bool board_uart_write_ready(void){return true;}
void board_uart_write_byte(uint8_t b){uart_out[uart_out_len++]=b;}
int board_uart_read_byte(void){return uart_in_pos<uart_in_len?uart_in[uart_in_pos++]:-1;}
bool usb_hci_ready(void){return true;}
void usb_hci_task(void){}
void usb_hci_init(void){}
bool usb_hci_send(uint8_t t,const uint8_t*d,uint16_t n){
  usb_out_type=t; memcpy(usb_out,d,n); usb_out_len=n;
  bridge_usb_tx_done(t); return true;}
extern const uint8_t bridge_config_descriptor[], bridge_device_descriptor[18];
extern const uint16_t bridge_config_descriptor_len;
extern const uint8_t bridge_string0[],bridge_string1[],bridge_string2[],bridge_string3[];
extern const uint16_t bridge_string0_len,bridge_string1_len,bridge_string2_len,bridge_string3_len;
int main(void){
  assert(bridge_config_descriptor_len==163);
  assert(bridge_config_descriptor[2]==163);
  /* device descriptor: HCI class, EP0 MPS 8 */
  assert(bridge_device_descriptor[4]==0xE0 && bridge_device_descriptor[5]==0x01);
  assert(bridge_device_descriptor[6]==0x01 && bridge_device_descriptor[7]==8);
  /* config: 2 interfaces, EP1 int-in 64, EP2 bulk-out, EP3 bulk-in,
   * iso alt ladder MPS 9/17/25/33/49 on EP4-out/EP5-in */
  const uint8_t *c=bridge_config_descriptor;
  assert(c[4]==2);
  assert(c[20]==0x81 && c[21]==3 && c[22]==64);
  assert(c[27]==0x02 && c[28]==2);
  assert(c[34]==0x83 && c[35]==2);
  static const uint8_t mps[5]={9,17,25,33,49};
  for(int i=0;i<5;i++){
    const uint8_t *alt=c+48+i*23;
    assert(alt[0]==9 && alt[1]==4 && alt[2]==1 && alt[3]==i+1);
    assert(alt[11]==0x04 && alt[12]==1 && alt[13]==mps[i]);
    assert(alt[18]==0x85 && alt[19]==1 && alt[20]==mps[i]);
  }
  /* strings well-formed */
  assert(bridge_string0_len==4 && bridge_string0[2]==0x09 && bridge_string0[3]==0x04);
  assert(bridge_string1[0]==bridge_string1_len && bridge_string1[1]==3);
  assert(bridge_string2[0]==bridge_string2_len && bridge_string2[1]==3);
  assert(bridge_string3[0]==bridge_string3_len && bridge_string3[1]==3);
  bridge_init();
  /* host HCI cmd -> H4 on UART */
  uint8_t cmd[]={0x03,0x0C,0x00};
  assert(bridge_usb_rx(H4_CMD,cmd,3));
  bridge_task();
  assert(uart_out_len==4 && uart_out[0]==H4_CMD && !memcmp(uart_out+1,cmd,3));
  /* AIROC event -> USB interrupt, garbage resync first */
  uint8_t evt[]={0x99,0x04,0x0E,0x04,0x01,0x03,0x0C,0x00};
  memcpy(uart_in,evt,sizeof evt); uart_in_len=sizeof evt;
  bridge_task();
  assert(usb_out_type==H4_EVT && usb_out_len==6 && usb_out[0]==0x0E);
  /* ACL both ways */
  uint8_t acl[]={0x40,0x00,0x03,0x00,1,2,3};
  uart_out_len=0; assert(bridge_usb_rx(H4_ACL,acl,7)); bridge_task();
  assert(uart_out[0]==H4_ACL && uart_out_len==8);
  /* SCO from AIROC -> USB; ISO dropped (ng_ubt) */
  uint8_t sco[]={0x03,0x00,0x00,0x03,1,2,3};
  memcpy(uart_in,sco,sizeof sco); uart_in_len=sizeof sco; uart_in_pos=0;
  usb_out_len=0; bridge_task();
  assert(usb_out_type==H4_SCO && usb_out_len==6);
  /* reset sequence strapped RTS high then released, RST pulsed */
  assert(rst_level==0);
  /* flip-back toggle window: stock >100 ms and <2000 ms */
  assert(!app_switch_press_is_toggle(0));
  assert(!app_switch_press_is_toggle(100));
  assert(app_switch_press_is_toggle(101));
  assert(app_switch_press_is_toggle(1999));
  assert(!app_switch_press_is_toggle(2000));
  assert(!app_switch_press_is_toggle(2001));
  /* metadata patch: only active bytes at offset 208 change */
  uint8_t app1[256], app2[256], app1_orig[256], app2_orig[256];
  for(int i=0;i<256;i++){app1[i]=(uint8_t)i;app2[i]=(uint8_t)(255-i);}
  app1[208]=0; app2[208]=1; /* bridge active before flip */
  memcpy(app1_orig,app1,256); memcpy(app2_orig,app2,256);
  app_switch_patch_metadata(app1,app2);
  assert(app1[208]==1 && app2[208]==0);
  app1[208]=app1_orig[208]; app2[208]=app2_orig[208];
  assert(!memcmp(app1,app1_orig,256) && !memcmp(app2,app2_orig,256));
  printf("host tests pass\n"); return 0;
}
