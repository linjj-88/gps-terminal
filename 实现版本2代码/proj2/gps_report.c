#include <string.h>
#include <stdio.h>
#ifndef _WIN32
#include "gprs_uart_show.h"
#endif
#include "net_client.h"
#include "keti2.h"

#define INTtoBCD(a) ( ((a)/10)*16 + (a)%10 )
#define BCDtoINT(i) ((((i & 0xf0) >> 4) * 10) + (i & 0x0f))

#define NET_FRAME_HEAD  0x7e	//网络祯头标志位
#define NET_FRAME_TAIL  0x7e	//网络祯尾标志位

unsigned char terminal_PHONE[6] = {0x01,0x87,0x59,0x00,0x69,0x38};//手机号018759006938（13组）
unsigned char terminal_ID[6] = {0x00,0x00,0x00,0x00,0x00,0x13};   //终端ID 000000000013（13组）

//GPS报警数据数据上报
int Position_Frame_Report(double Latitude, double Longitude, long UTC_Date, double UTC_Time);

//GPS数据封装
static int Send_To_Netcenter(int instruction, int data_len, unsigned char *data);

//时间装换函数
static long change_date_time(long UTC_Date);

//校验和算法
static unsigned char Xor_Checkout(unsigned char *pStr, int size);

//$GPRMC,063901.749,A,3802.3914,N,11429.9982,E,0.00,276.78,300911,,,A*6C
//$GPGGA,065411.732,3802.3709,N,11430.0397,E,1,07,1.6,284.9,M,-14.6,M,,0000*7A

#if 0
void main(void)
{
	Position_Frame(3802.3914, 11430.0397, 181024, 110801.112);
	return;
}
#endif

//位置报警信息汇报   0x0200
int Position_Frame_Report(double Latitude, double Longitude, long UTC_Date, double UTC_Time)
{
	int i, ret = 0;
	int data_len = 0;
	int D_lat, D_lon; 
	unsigned char lat[4]; //实际纬度：38.123456,扩大100万倍转换成十六进制进行传输
	unsigned char lon[4]; //实际经度：114.123456,扩大100万倍转换成十六进制进行传输
	unsigned char date[3];
	unsigned char time[3];	
	unsigned char mileage[4];
	long tmp;
	long UTC_Date1;
	double mileage_calc;
	k2_lock(); mileage_calc = g_mileage_km * 10.0; k2_unlock(); /* 0.1km单位 */
	
	unsigned char data[40] = {0};

	unsigned char give_alarm_flag[8] = {0,0,0,0,0,0,0,0};
	/* 动态状态: 报警bit15(蜂鸣器), 状态bit1已定位/bit22箱门开/bit23风扇开 */
	k2_lock();
	if (g_k2.gps_fix)
		give_alarm_flag[7] |= 0x02; /* 状态bit1 已定位 */
	if (g_k2.temp_alarm || g_k2.door_alarm || g_plat_door_alarm)
		give_alarm_flag[2] |= 0x80;
	if (g_k2.door_open)
		give_alarm_flag[5] |= 0x40;
	if (g_k2.fan_on)
		give_alarm_flag[5] |= 0x80;
	if (g_plat_fatigue == 1)
		give_alarm_flag[3] |= 0x04; /* 报警bit2 疲劳驾驶 */
	k2_unlock();
	unsigned char gnss_data1[6] = {0,0,0,0,0,0};	//高程、速度、航向给0简化。
	
	
	memcpy(&data[data_len], &(give_alarm_flag), 8);
	data_len += 8;

  
	D_lat = ((long)((long)(Latitude*10000)%1000000/10000.0/60.0*10000000)/10000000.0 \
			+ (long)(Latitude/100))*1000000;
	lat[0] = D_lat/256/256/256%256;
	lat[1] = D_lat/256/256%256;
	lat[2] = D_lat/256%256;
	lat[3] = D_lat%256;


	for(i=0; i<4; i++)
	{
		data[data_len++] = lat[i];		//纬度
	}
	
	D_lon = ((long)((long)(Longitude*10000)%1000000/10000.0/60.0*10000000)/10000000.0 
			+ (long)(Longitude/100))*1000000;
	lon[0] = D_lon/256/256/256%256;
	lon[1] = D_lon/256/256%256;
	lon[2] = D_lon/256%256;
	lon[3] = D_lon%256;
	
	for(i=0; i<4; i++)
	{
		data[data_len++] = lon[i];	//经度
	}

	memcpy(&data[data_len], &(gnss_data1), 6);
	data_len += 6;
  
	//平台按UTC解析（内部+8显示北京时间），直接发UTC日期，不做跨日换算
	UTC_Date1 = UTC_Date;
	
	//date	 201113
	date[0] = INTtoBCD(UTC_Date1%100);
	date[1] = INTtoBCD(UTC_Date1/100%100);
	date[2] = INTtoBCD(UTC_Date1/10000%100);
	
	//UTC_time 063901.749
	tmp = (long)UTC_Time;
	//平台按UTC解析（内部+8显示北京时间），直接发UTC时间
	time[0] = INTtoBCD(tmp/10000%100);// UTC小时
	time[1] = INTtoBCD(tmp/100%100);
	time[2] = INTtoBCD(tmp%100);
	
	
	for(i=0; i<3; i++)
	{
		data[data_len++] = date[i];	//时间 年月日
	}
  
  
	for(i=0; i<3; i++)
	{
		data[data_len++] = time[i];	//时间 时分秒
	}
	
	data[data_len++] = 0x01;//附加信息 里程ID
	data[data_len++] = 0x04;//附加信息 里程 长度
	
	mileage[0] = (unsigned long)(mileage_calc)/256/256/256%256;
	mileage[1] = (unsigned long)(mileage_calc)/256/256%256;
	mileage[2] = (unsigned long)(mileage_calc)/256%256;
	mileage[3] = (unsigned long)(mileage_calc)%256;

	for(i=0; i<4; i++)
	{
		data[data_len++] = mileage[i];	//里程值
	}
	/* 附加信息 0xE1 样品箱温度 WORD 有符号 1/100C 补码 */
	{
		short tv;
		k2_lock(); tv = (short)(g_k2.temp * 100.0f); k2_unlock();
		data[data_len++] = 0xE1;
		data[data_len++] = 0x02;
		data[data_len++] = (tv >> 8) & 0xff;
		data[data_len++] = tv & 0xff;
	}

	ret = Send_To_Netcenter(0x0200, data_len, data);

	return ret;
}

//utc时间转北京时间需要+8小时，跨日、跨月、跨年时候需要特殊处理。
//也可去掉转换，直接使用utc时间上报。
long change_date_time(long UTC_Date)
{
	unsigned char max_day[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};	
	unsigned int year, month, day;
	long UTC_Date1;
	
	year  = (UTC_Date%100) + 2000;
	month = UTC_Date/100%100;
	day   = UTC_Date/10000;

	if(month == 2)
	{
		if((year<3000) && (year>2000))
		{
			if(((year%4) == 0) && ((year%100) != 0))
			{
				max_day[1] = 29;	
			}
			else
			{
				if((year%400) == 0)
				{
					max_day[1] = 29;
				}
				else
				{
					max_day[1] = 28;
				}
			}
		}
	}		

	if(day == max_day[month - 1])
	{
		if(month == 12)
		{
			UTC_Date1 = year - 2000 + 10101;	 //year,month,day
		}
		else
		{
			UTC_Date1 = (month+1)*100 + year - 2000  + 10000;	//month,day
		}
	}
	else
	{
		UTC_Date1 = UTC_Date + 10000;	//day+1（原代码未初始化UTC_Date1，已修复）
	}
	
	return UTC_Date1;
}	


//发送到网络
int Send_To_Netcenter(int instruction, int data_len, unsigned char *data)
{
	int i, j, ret= 0, len = 0, len1 = 0, Net_Send_Datalen;
	unsigned char Net_SendBuf[1000] = {0};//网络发送缓存
	unsigned char deststring[1003] = {0};
	unsigned char sendBuf[1003] = {0};
 	unsigned char temp[25] = {0};
	unsigned char message_len[2];
	unsigned char terminal_SIM[6];
	
	static int message_serial_number = 0;
	int message_bag_total_num = 0;
	int message_bag_num = 0;
	
	message_len[0] = (data_len/256%256)&(0x03);
	message_len[1] = data_len%256;
  
	sendBuf[0] = NET_FRAME_HEAD;//标志位
	sendBuf[1] = instruction>>8;   //消息ID   以下是消息头
	sendBuf[2] = instruction%256;  //消息ID
  
	memcpy(sendBuf+3,&message_len, 2);
	
	memcpy(&sendBuf[5], terminal_PHONE, 6);//终端手机号
	memcpy(&sendBuf[11], terminal_ID, 6);//终端ID
  

	message_serial_number++;//消息流水号每发送一次加一


	sendBuf[17] = message_serial_number/256%256;//消息流水号
    sendBuf[18] = message_serial_number%256;
  
	sendBuf[19] = message_bag_total_num/256%256; //消息包封装-消息总包数
	sendBuf[20] = message_bag_total_num%256;
  
	sendBuf[21] = message_bag_num/256%256;       //消息包封装-包序号
	sendBuf[22] = message_bag_num%256;//
  
	memcpy(&sendBuf[23], data, data_len);//消息体  48
	
	sendBuf[data_len+23] = Xor_Checkout(&sendBuf[1], data_len+23);//从消息头开始计算异或求校验
	sendBuf[data_len+24] = NET_FRAME_TAIL;//网络帧结尾 //共len+25个字节

 #if 0
	for(i=0; i<data_len+25; i++)
	{
		printf("%02X ", sendBuf[i]);
	}
	printf(" == 1转义前\r\n");
#endif
	
	//数据转义:
	Net_Send_Datalen = data_len + 25;
	memset(Net_SendBuf, 0, sizeof(Net_SendBuf));
	Net_SendBuf[0] = sendBuf[0];

	for(i=1,j=1; i<Net_Send_Datalen-1; i++)//除去头尾的网络串转义0x7e->0x7d 0x02; 0x7d->0x7d 0x01;
	{
		if(*(sendBuf+i) == 0x7e)
		{
			Net_SendBuf[j++] = 0x7d;
			Net_SendBuf[j++] = 0x02;
		} 
		else if(*(sendBuf+i) == 0x7d)
		{
			Net_SendBuf[j++] = 0x7d;
			Net_SendBuf[j++] = 0x01;
		}
		else
		{
			Net_SendBuf[j++] = *(sendBuf+i);
		}
	}

	Net_SendBuf[j++] = NET_FRAME_TAIL;//网络帧结尾
	Net_Send_Datalen = j;

	//数据上报: 如实返回发送结果
	return net_send_data(Net_SendBuf, Net_Send_Datalen) == 0 ? 1 : 0;
}

unsigned char Xor_Checkout(unsigned char *pStr, int size)
{
	int i;
	unsigned char x_or;
	
	x_or = *pStr;
	for(i=1; i<size ; i++)
	{
		x_or ^= *(pStr+i);	
	}
	return x_or;
}

/* 终端心跳 0x0002, 无消息体 */
int Heartbeat_Frame_Report(void)
{
	return Send_To_Netcenter(0x0002, 0, NULL);
}

/* 平台下行处理: 0x8811门报警 0x8812风扇 0x8813电话 0x8818疲劳 0x8819阈值
   frame为转义还原后的完整帧(含首尾7E), 返回1表示已处理 */
int Downlink_Handle(unsigned char *f, int m)
{
	int msg, serial, blen;
	unsigned char *body;
	if (m < 25 || f[0] != 0x7e) return 0;
	msg = (f[1] << 8) | f[2];
	blen = ((f[3] & 0x03) << 8) | f[4];
	serial = (f[17] << 8) | f[18];
	body = f + 23;
	if (23 + blen > m) return 0;
	if (msg == 0x8811) {
		/* 真实平台帧可能无独立消息体(同组实测兼容): 取头后首字节或帧内末字节 */
		int on = (blen >= 1) ? body[0] : ((m >= 26) ? f[23] : f[m - 2]);
		k2_lock(); g_plat_door_alarm = on ? 1 : 0; k2_unlock();
		printf("[平台] 0x8811 样品箱门开报警: %s\n", on ? "开报警" : "解除");
	} else if (msg == 0x8812 && blen >= 1) {
		k2_lock(); g_plat_fan = body[0] ? 1 : 0; k2_unlock();
		printf("[平台] 0x8812 风扇命令: %s\n", body[0] ? "开" : "关");
	} else if (msg == 0x8813 && blen >= 1) {
		char phone[16]; int i, n = blen > 12 ? 12 : blen;
		for (i = 0; i < n && body[i]; i++) phone[i] = body[i];
		phone[i] = 0;
		printf("[平台] 0x8813 报警电话: %s\n", phone);
	} else if (msg == 0x8818 && blen >= 1) {
		k2_lock(); g_plat_fatigue = body[0]; k2_unlock();
		printf("[平台] 0x8818 作业状态: %d\n", body[0]);
	} else if (msg == 0x8819 && blen >= 4) {
		short hi = (short)((body[0] << 8) | body[1]);
		short lo = (short)((body[2] << 8) | body[3]);
		unsigned char ack[9]; int result = 0;
		if (hi > lo) {
			k2_lock(); g_temp_max = hi / 100.0f; g_temp_min = lo / 100.0f; k2_unlock();
			printf("[平台] 0x8819 温度阈值: %.2f ~ %.2f C\n", lo/100.0, hi/100.0);
		} else result = 1;
		ack[0]=serial>>8; ack[1]=serial&0xff; ack[2]=0x88; ack[3]=0x19; ack[4]=result;
		k2_lock(); hi=(short)(g_temp_max*100.0f); lo=(short)(g_temp_min*100.0f); k2_unlock();
		ack[5]=(hi>>8)&0xff; ack[6]=hi&0xff; ack[7]=(lo>>8)&0xff; ack[8]=lo&0xff;
		Send_To_Netcenter(0x0019, 9, ack);
		fflush(stdout);
		return 1;
	} else {
		return 0;
	}
	fflush(stdout);
	/* 终端通用应答 0x0001 */
	{
		unsigned char ack[5];
		ack[0]=serial>>8; ack[1]=serial&0xff; ack[2]=msg>>8; ack[3]=msg&0xff; ack[4]=0;
		Send_To_Netcenter(0x0001, 5, ack);
	}
	return 1;
}
