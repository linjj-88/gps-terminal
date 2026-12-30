#include <string.h>
#include <stdio.h>
#ifndef _WIN32
#include "gprs_uart_show.h"
#endif
#include "net_client.h"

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
	double mileage_calc = 0.0;
	
	unsigned char data[40] = {0};

	unsigned char give_alarm_flag[8] = {0,0,0,0,0,0,0,2};	//报警=0，状态=2（平台已定位记录均为2）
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
	
	mileage[0] = (unsigned long)(mileage_calc/100)/256/256/256%256;
	mileage[1] = (unsigned long)(mileage_calc/100)/256/256%256;
	mileage[2] = (unsigned long)(mileage_calc/100)/256%256;
	mileage[3] = (unsigned long)(mileage_calc/100)%256;

	for(i=0; i<4; i++)
	{
		data[data_len++] = mileage[i];	//里程值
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

	//车载定位数据
	printf("TX frame (hex):\n");
	for(i=0; i<Net_Send_Datalen; i++) {
		printf("%02X ", Net_SendBuf[i]);
	}
	printf("\n");
	
	//数据上报
	net_send_data(Net_SendBuf, Net_Send_Datalen);

	return 1;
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
