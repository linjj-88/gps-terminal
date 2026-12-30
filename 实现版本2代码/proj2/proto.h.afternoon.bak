#ifndef PROTO_H
#define PROTO_H

#include <stdint.h>

/* 0x0200 状态位 */
#define ST_ACC          (1u << 0)
#define ST_FIX          (1u << 1)
#define ST_DOOR         (1u << 22)
#define ST_FAN          (1u << 23)
#define ST_RELAY        (1u << 24)
#define ST_ACCESS       (1u << 25)

/* 0x0200 报警位 */
#define ALM_EMERG       (1u << 0)
#define ALM_SPEED       (1u << 1)
#define ALM_FATIGUE     (1u << 2)
#define ALM_BUZZER      (1u << 15)
#define ALM_FLAME       (1u << 17)
#define ALM_GAS         (1u << 18)
#define ALM_ALCOHOL     (1u << 19)
#define ALM_LIGHT       (1u << 20)

typedef void (*proto_downlink_cb)(unsigned char msgid,
                                  const unsigned char *body, int body_len,
                                  unsigned short serial);

/* 初始化：注册下行回调 */
void proto_init(proto_downlink_cb cb);

/* 发送心跳 0x0002 */
int proto_send_heartbeat(void);

/* 终端通用应答 0x0001 */
int proto_send_ack(unsigned short serial, unsigned short ack_id, unsigned char result);

/* 温度阈值应答 0x0019 */
int proto_send_temp_ack(unsigned short serial, unsigned char result,
                        short upper, short lower);

/* 收流解析：喂入原始字节，内部组帧、去转义、校验、分发 */
void proto_recv_feed(const unsigned char *data, int len);

/* 供 0x0200 组包读取当前流水号 */
unsigned short proto_next_serial(void);

#endif
