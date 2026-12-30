# 课题2 进度笔记

> **恢复更正（2026-12-29）**：已按课件恢复到 2026-12-28 11:03 前基线，60/60 逆序成功；proto 下午叠加已移出构建，下午版保存在 `recovery-20261229-current-wrong`；在线问题按第4课时板上 quectel-CM/默认路由验证。以下为历史记录，未改写。

---

## 2026-12-28 下午（在做，未测试）

### 本轮新增（对齐 V2.1 协议 + 模拟器）
1. **新增 `proto.c/h` 协议层**：
   - 帧组包/去转义/XOR校验/分发；发送互斥锁（net_send_data 也有锁）
   - `proto_send_heartbeat()` 心跳 0x0002（hb_thread 每30s）
   - `proto_send_ack()` 终端通用应答 0x0001（除8819外所有下行自动回）
   - `proto_send_temp_ack()` 温度阈值应答 0x0019
   - `proto_recv_feed()` 收流喂入，组帧分发
   - 流水号与 0x0200 的 `Send_To_Netcenter` **共用** `proto_next_serial()`
2. **下行处理 `on_downlink`**（main.c）：
   - 0x8811 门开报警 → g_k2.door_alarm + report_now（蜂鸣链路）
   - 0x8812 风扇开关 → fan_set() + 同步 g_k2.fan_on + report_now
   - 0x8813 电话号码打印
   - 0x8816 准入 → boot_done
   - 0x8817 解锁/锁车打印
   - 0x8818 疲劳/野外超时 → 复用报警蜂鸣 + report_now
   - 0x8819 温度阈值 → 更新 g_temp_min/max（校验上>下），回 0x0019
3. **线程**：`net_rx_thread`（持续收流喂 proto，断线自动重连）、`hb_thread`（30s心跳）
4. **0x0200 按 V2.1 位定义**（gps_report.c）：
   - 状态：bit0=ACC, bit1=定位, bit22=样品箱门, bit23=风扇（读 g_k2）
   - 报警：bit15=蜂鸣器（g_k2.alarm）
   - 0xE1 温度 TLV = 真实 g_k2.temp×100 有符号
5. **状态变化立即上报**（协议要求）：门/风扇/报警状态变 → g_k2.report_now=1 → report_thread 立即补发一帧
6. **uppath 兼容两种格式**：
   - A: 轨迹 `日期 时间 经度 纬度 ...`（空格，含表头自动跳过；**日期YYMMDD→转DDMMYY**）— `track_museum.txt`（博物馆到地大63点）
   - B: `纬度,经度[,ddmmyy,hhmmss]`
7. **net_client 加 `net_recv_raw()`**（含断线检测）；`net_send_data` 加发送锁
8. **下行报警同步 `g_k2.alarm`**：0x8811/0x8818 设 door_alarm 时同步 `alarm = temp_alarm || door_alarm`（LED 线程读 alarm）
9. **按键日志**：`[KEY] code=0x..`（回来诊断按键用；非 0x03 一律翻下一页）
10. **gps_report.c 清警告**：删无用变量、`change_date_time` 整段 `#if 0`——**`-Wall` 零警告**
11. **修复 net_ok 永真 bug**：`Send_To_Netcenter` 原先无视 `net_send_data` 返回值恒 `return 1` → 现失败返 -1，`report_thread` 的 `net_ok` 才能正确反映断网
12. **0x8001 日志修正**：ack_for 原先打成流水号，现 `ack_serial` + `ack_for`(消息ID) 分开打印
13. **竞态修复**：
    - `Position_Frame_Report` 原先裸读 `g_k2`（temp/door/fan/alarm/fix）→ 现持 `k2_lock` 快照
    - 0x8819 更新 `g_temp_min/max` 原先无锁 → 现加锁；失败回执先读值释放锁再发（避免持锁做网络IO）
14. **协议核对完毕**：0x0200 体布局（报警DWORD@0 状态DWORD@4 纬度 经度 高程 速度 方向 时间BCD[6]）、状态位 TABLE7、报警位 TABLE8、消息头 22B、0x8819/0x0019 格式——**与 V2.1 全部一致**
15. **数码管温度显示镜像 bug 修复**：`seg_temp` 原先高位在前 + `k2_seg_show` 倒序写出 = 屏上 25.3 显示成 3.52；改为低位在前（与 `seg_int` 一致）
16. **自动轮显首帧修复**：退出 manual 进 auto 时 `last_cycle` 重置为当前时间，避免立即多翻一页
17. **门报警解除逻辑修复**：原 `door_thread` 只在 `open_sec>0` 的关跳变清报警 → 平台 0x8811 在门已关时下发会卡死；改为**门关闭循环内就清** `door_alarm`（协议：bit22=0 后解除），且只在状态翻转时置 `report_now` 防重复上报
18. **NMEA 缓冲溢出保护**：rx 将满且无换行 → 清空防卡死
19. **alarm 派生统一**：door_thread 关门/超时两处改 `alarm = temp_alarm || door_alarm`，杜绝硬赋值遗漏温报警

### 编译产物（最新）
- `D:\share\mycode\proj2\keti2` **710769B @15:35**，MD5 `60C24583497D1DB6E2C07674AD9D85A3`，HTTP 200 可下
- 编译命令：`gcc -static -Wall -o keti2 main.c net_client.c gps_report.c proto.c -lpthread` **EXIT=0 零警告**
- 快照：`D:\share\mycode\proj2\snap_20261228\`
- 源码已同步 VM `/tmp/dl/`；HTTP 目录齐全（keti2/5个ko/path_sample/track_museum/全部源码）

### 板上恢复（来了直接贴）
```bash
cd /tmp
busybox wget http://192.168.1.102:8080/keti2
busybox wget http://192.168.1.102:8080/track_museum.txt
busybox wget http://192.168.1.102:8080/path_sample.txt
chmod +x /tmp/keti2
# 驱动若已 insmod 就跳过；缺了：
# insmod /tmp/fs6818_led.ko; insmod /tmp/fs6818_pwm.ko; insmod /tmp/key-zlg72128.ko
# insmod /tmp/dc_motor_driver.ko; insmod /tmp/light_electric_driver.ko
# mknod /dev/led c 500 0
cd /tmp && ./keti2
```

### 验收清单（等用户回来测）
- [ ] help / info / threshold / uppath path_sample.txt / uppath track_museum.txt
- [ ] GPS 10s 上报 0x0200 ret=1 + 平台显示（需 EC20）
- [ ] 门开30s蜂鸣（逻辑已验证，新二进制复测）
- [ ] 门/风扇状态变化立即上报（看 [RPT] state-change 日志）
- [ ] 心跳 0x0002 每30s（看 [HB] 日志）
- [ ] 平台下发 0x8812 风扇、0x8819 阈值 → 板上动作 + 0x0019 应答

---

## 2026-12-26 中午收工 · 下午从这继续

### 已完成
1. **平台 API 全部挖通**（SPA 是 Vite 打包，前端 JS 已存档分析）
   - 登录 `POST /api/auth/login {username,password}` → `{code:200,data:{token}}`
   - 请求头 `Authorization: Bearer <token>`；响应包装 `{code,msg,data}`，code≠200 即失败
   - 关键端点：`/terminal/list|page|status`、`PUT /terminal`（改终端）、`/position/latest|track`、`/config/thresholds`、`/alarm/*`
   - **阈值配置**：TEMP 2~30℃（enabled=0）、DOOR 门开超时 8 秒（enabled=1）
   - 中文字段 PUT 必须 `[Text.Encoding]::UTF8.GetBytes($body)` 作 body，否则变 `?`
2. **协议修复（gps_report.c）**：时间发 UTC（去+8、去跨日换算）、状态 DWORD=`{0,0,0,0,0,0,0,2}`（2=已定位）、PHONE/ID 分开两数组 BCD
   - terminalCode 已 PUT 改成 12 位 `000000000013`（匹配关键）
   - 平台 `position/latest` 返回 `located:true`、心跳实时刷新 ✓
3. **terminal_gps.c 写完**（板载 GPS 单测：AT+QGPS=1 → ttyUSB1 读 NMEA → 1s打印 10s上报，支持循环模式）
4. **keti2 主框架写完**（main.c + keti2.h，6线程 + 命令行）
   - 线程：LED状态机 / 数码管显示+按键(0x03 prev, 0xf7 next, 10s无键自动轮播3s/页) / 温度LM75(i2c-2)+风扇联动 / 箱门超时8s报警 / 蜂鸣器(pwm) / GPS+10s上报
   - 命令：`help` `info` `uppath <文件>`
   - LED：启动绿200/300共5秒 → 报警RGB序列 → 无GPS/无网络R300-200G300-200B300-200 → 正常绿200/1000
5. **编译部署**：VM 内 toolchain-4.3.2 静态编译 `keti2`、`terminal_gps`，部署 VM `/source/rootfs/test/`；源码全在 `D:\share\mycode\proj2\`
6. **fs6818_pwm.ko 编好**（板子原来没有）：kernel树 `/home/linux/workdir/linux-3.4.39/` + `toolchain-4.6.4/bin/arm-linux-`，已存 `D:\share\mycode\proj2\fs6818_pwm.ko`
7. **文件传输通道打通**：VM HTTP 服务 `192.168.1.102:8080`（nohup python SimpleHTTPServer，服务目录 `/tmp/dl`，含 keti2/terminal_gps/quectel-CM/gprs_test/path_sample.txt/两个ko）；板子用 `busybox wget` 下载成功
8. **板上关键发现**：
   - **EC20 全枚举 ttyUSB0~3，内核自带 QMI/GobiNet 驱动 → 不用烧 QMI 内核！**
   - 板子 eth0=192.168.1.103，与 VM 同网段互通；板子有 busybox wget/tftp
   - 驱动节点：/dev/pwm(501,0) /dev/zlg72128-0(10,41) /dev/input/event4(13,68) /dev/dc_motor(10,40) /dev/infrared 都 insmod 出来了；**/dev/led 要手动 `mknod /dev/led c 500 0`**（静态号500:0）
   - 缺的 ko：fs6818_led.ko（桌面课时3拷来）、fs6818_pwm.ko（今早编的）
9. **上午最后一次实跑（都通了）**：
   - `quectel-CM` 拨号成功：SIM_READY、LTE、IP 10.32.244.55
   - keti2 启动：`AT+QGPS=1`→OK、`[net] connected 203.0.113.100:15343` ✓
   - LED 状态机正常（启动绿闪→无信号RGB轮闪，因为还没定位）
   - **最后板子疑似重启，/tmp 被清空**（./keti2 not found）

## 下午恢复步骤（按顺序执行）

```bash
# 0. 先看板子状态（确认是否重启过）
uptime
ls -l /tmp/          # 空=重启过，走下面全套；有文件=跳到第3步
ls /test/            # 昨天的 terminal_gps/quectel-CM 可能在这（持久分区）

# 1. 重新下载（VM HTTP 服务应该还在，若板子 wget 连不上，告诉我重启VM服务）
cd /tmp
busybox wget http://192.168.1.102:8080/keti2
busybox wget http://192.168.1.102:8080/quectel-CM
busybox wget http://192.168.1.102:8080/path_sample.txt
busybox wget http://192.168.1.102:8080/fs6818_led.ko
busybox wget http://192.168.1.102:8080/fs6818_pwm.ko
chmod +x /tmp/keti2 /tmp/quectel-CM

# 2. 驱动+节点
insmod /tmp/fs6818_led.ko
insmod /tmp/fs6818_pwm.ko
insmod /key-zlg72128.ko
insmod /dc_motor_driver.ko
insmod /fs6818b_test/driver/xx18_infrared.ko
mknod /dev/led c 500 0

# 3. 拨号（等 Lease obtained）
/tmp/quectel-CM &

# 4. 主程序（室内搜星1-3分钟，最好靠窗）
cd /tmp && ./keti2
```

### 下午第一个验证目标
- 出现 `[GPS] fix UTC ... lat=... lon=...` → 定位成功
- 出现 `[RPT] 0x0200 ret=1` → 板子→平台上报成功
- LED 变成 绿200ms/1000ms 正常模式
- 平台 http://203.0.113.100/ 看冀A000013 实时点位
- **若3分钟没 fix**：Ctrl+C 后 `cat /dev/ttyUSB1` 看有没有 $GPRMC 滚动，贴给我

## 待办（验证通过后）

1. **修坐标 bug（昨天遗留）**：`gps_report.c` 65-79行 D_lat/D_lon 组包转换公式精度丢失
   - 现象：打印 38.1989/115.0709 vs 平台存 38.1243/114.6693
   - 打印公式（terminal_gps.c 145-146行）是对的，组包公式改成一致 → 重编译 → 重验
2. Xshell 乱码：选项→终端→编码→**UTF-8**
3. keti2 传感器联调：按键翻页实际键码确认（看 `[按键] code=`）、温度读数、箱门开8秒报警、uppath 上传 path_sample.txt
4. 收队友 `team_modules.zip` → `D:\share\team_inbox\` → 整合进主线程
5. 等平台 23:59 封顶脏点位自然过期（昨天的，明天恢复）

## 关键信息速查

- 平台：http://203.0.113.100/ 账号 sample/******；API 基址 /api/；登录 POST /api/auth/login
- 我们组终端：terminalCode=000000000013（12位！）phone=18759006938 plate=冀A000013 id=32 team=13组
- 协议：0x0200帧，时间发UTC（平台+8显示），状态DWORD=2已定位；数据端口 **15343**（PPT写的端口是错的）
- 板子：eth0=192.168.1.103；EC20=ttyUSB0~3（AT口=ttyUSB2，NMEA口=ttyUSB1）；内核3.4.39 自带QMI
- VM：192.168.1.102；HTTP服务 python -m SimpleHTTPServer 8080 服务/tmp/dl（重启VM要重开）
- vmrun：`D:\VMware\vmrun.exe -T ws -gu linux -gp 1`，runScriptInGuest 传**脚本文本**（不是路径），重定向 /tmp 再 copyFileFromGuestToHost 取回
- 板编译：用户态 toolchain-4.3.2 arm-none-linux-gnueabi-gcc -static；内核模块 toolchain-4.6.4 arm-linux- + KERNELDIR=/home/linux/workdir/linux-3.4.39/
- Windows protocol_test 循环进程：已不在运行（别再开，污染平台数据）
- 源码全在 `D:\share\mycode\proj2\`（main.c/keti2.h/terminal_gps.c/gps_report.c/net_client.c/Makefile/Makefile.pwm/fs6818_*.ko/path_sample.txt）
