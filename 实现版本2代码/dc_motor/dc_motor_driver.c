#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/miscdevice.h> 
#include <linux/fs.h> /*file_operations*/
#include <linux/slab.h> /* kzalloc */
//#include <asm-generic/uaccess.h> /* copy_from_user() */
#include <linux/delay.h> /* sleep()*/

#include <linux/i2c.h>

#include <linux/gpio.h> /*gpio_*()*/
//nexell soc headers
#include <mach/platform.h>
#include <mach/devices.h> /*PAD_GPIO_*Need*/
#include <mach/soc.h>   /*设置gpio模式使用*/

/*
 *Description of This Driver
 * */
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("Driver for 6818M4's dc_motor");
MODULE_AUTHOR("Farsight yanfa <support@farsight.com.cn>");
MODULE_VERSION("V1.0");

//关系到设备的名字 /dev/DEVICE_NAME
#define DEVICE_NAME "dc_motor"

/*********************调试使用*************************************/
//#define DEBUG
//调试打印信息
#ifdef DEBUG
#define LOGD(fmt, args...) \
	{printk(KERN_INFO "<<-Device:%s->> line %d at %s ", DEVICE_NAME, __LINE__, __func__); \
		printk(KERN_INFO fmt, ##args);}
#else
#define LOGD(fmt, args...) (void)(0);
#endif
//正常提示信息
#define LOGI(fmt, args...) {printk(KERN_INFO fmt, ##args);}
//错误提示信息
#define LOGE(fmt, args...) {printk(KERN_ERR fmt, ##args);}
/***************************************************************/

/************************IOCTL CMD******************************/
/*
 * 	IOCTL CMD
 * 	_IOWR(type, nr, size)
 * */
#define IOCTL_MAGIC 	'D'
#define DC_MOTOR_ON 	_IO(IOCTL_MAGIC, 0) 
#define DC_MOTOR_OFF 	_IO(IOCTL_MAGIC, 1) 
#define DC_MOTOR_DIR	_IOW(IOCTL_MAGIC, 2, int)	
#define DC_MOTOR_RATE	_IOW(IOCTL_MAGIC, 3, int)
/**************************************************************/

enum {
	DEVICE_OFF,
	DEVICE_ON,
};
enum {
	CTR_DIR_PIN = 0,
	CTR_FAN_ROTATION,
};

/**************************GPIO resource****************************/
#define USED_GPIO   "GPIOC30,GPIOC6"
/*
 *	GPIO列表
 *	dc_motor:	D12--> GPIOC30 control direction
 *				D13--> GPIOC6
 * */
static unsigned long gpio_table[] = {
	PAD_GPIO_C + 30,
	PAD_GPIO_C + 6,
};

#define GPIO_NUM (sizeof(gpio_table) / sizeof(unsigned int))
/****************************************************************/


struct dc_motor {
	struct i2c_client *client;
	struct miscdevice misc;
	struct delayed_work work;
	
};
int open_flag = 0;
int dir = 0;
int rate = 0;
//struct i2c_client *client;

/*
 *	控制电机转动
 * */
static void ctrl_fan_rotation(int val) 
{
	gpio_set_value(gpio_table[CTR_DIR_PIN], val);
	if (val == DEVICE_ON) 
		dir = 1;
	else 
		dir = 0;
}
/*
 *重置某一个设备状态操作
 * */
static void dev_reset(int nr, int state)
{
	gpio_direction_output(gpio_table[nr], state);
}

static void dc_motor_set_rate(struct dc_motor *dev, unsigned char rate)
{
//	struct dc_motor *dev = container_of(filp->private_data, 
//							struct dc_motor, misc);

	unsigned char buf[2] = 
		{(rate >> 4) &0x0f, (rate << 4) &0xf0};
	int ret = 0, retry_val = 0;

	struct i2c_msg msg[] = {
		{dev->client->addr, 0, sizeof(buf), buf},
	};

	LOGD("buf[0] = %02x, buf[1] = %02x\n", buf[0], buf[1]);

retry:
	ret = i2c_transfer(dev->client->adapter, msg, ARRAY_SIZE(msg));
	if (ret != 1) {
		if (retry_val++ ==5)
			return;
		goto retry;
	}
}
/*
 *	通过两个引脚控制正转与反转，其中一个引脚(OA)为GPIOC30,
 *	另外一个引脚则是通过i2c接口的DAC芯片与电机(OB)相连，通过
 *	当给DAC芯片写入某一个值时，可以控制输出到电机OB引脚的电压，
 *	此时我们通过控制(OA)引脚的高低电平可以实现正转以及反转
 *
 * */
static long dev_ioctl(struct file *filp, unsigned int cmd,
		unsigned long arg)
{
	//获取设备结构体
	struct dc_motor *dev = container_of(filp->private_data, 
							struct dc_motor, misc);
	int data = -1;

	//判断魔数是否一致
	if (_IOC_TYPE(cmd) != IOCTL_MAGIC)
		return -ENOTTY;
	//判断基数是否超出范围
	if (_IOC_NR(cmd) > 4)
		return -ENOTTY;
	//判断是否有传递的参数，如果有则从用户空间拷贝
	if (_IOC_DIR(cmd) == _IOC_WRITE) {
		 //success : 0 
		 //fail    :返回未完成拷贝的字节数
		if (copy_from_user((void*)&data, (void *)arg, sizeof(data))) {
			return -EFAULT;
		}
	}

	LOGI("<%s> cmd:%d, data:%d\n", DEVICE_NAME, cmd, data);

	switch (cmd) {
	case DC_MOTOR_ON:
		if (!open_flag) {
			dc_motor_set_rate(dev, rate);
			ctrl_fan_rotation(DEVICE_OFF);
			open_flag = 1;
			LOGI("<%s> open!!!\n", DEVICE_NAME);
		}
		break;
	case DC_MOTOR_OFF:
		dc_motor_set_rate(dev, 0x00);
		ctrl_fan_rotation(DEVICE_OFF);
		open_flag = 0;
		LOGI("<%s> close!!!\n", DEVICE_NAME);
		break;
	case DC_MOTOR_RATE:
		rate = data;
		dc_motor_set_rate(dev, rate);
		LOGI("<%s> set rate:%d!!!\n", DEVICE_NAME, rate);
		break;
	case DC_MOTOR_DIR:
		if (open_flag) {
			LOGI("<%s> change dir-->%s\n", DEVICE_NAME, data == 1 ? "foreward" : "reverse");
			dc_motor_set_rate(dev, rate);
			ctrl_fan_rotation(data);
			//gpio_set_value(gpio_table[CTR_DIR_PIN], data);
			LOGI("<%s> set rate:%d!!!\n", DEVICE_NAME, rate);
		}
		break;
	}
	return 0;
}

static int dev_open(struct inode *inode, struct file *filp)
{
	//获取设备结构体
	struct dc_motor *dev = container_of(filp->private_data, 
							struct dc_motor, misc);
	int i = 0, err = 0;

	/*
	 * 	Request GPIO resource
	 * */
	for(i = 0; i < GPIO_NUM; i++) {
		err = gpio_request(gpio_table[i], USED_GPIO);
		if (err) {
			LOGE("Failed to request device <%s's gpio[%d] :%s> errno = %d\n", 
					DEVICE_NAME, i, USED_GPIO, err);
			if (i > 0)
				goto err_gpio_request;
			return err;
		}
	}
	LOGI("<%s> %s request successfully\n ", DEVICE_NAME, USED_GPIO);
	/*
	 * Init Used Gpio
	 */
	for (i = 0; i < GPIO_NUM; i++) {
		//设置引脚功能为GPIO模式
		nxp_soc_gpio_set_io_func(gpio_table[i], PAD_FUNC_ALT0);
		//配置引脚为输出模式
		nxp_soc_gpio_set_io_dir(gpio_table[i], PAD_MODE_OUT);
		nxp_soc_gpio_set_io_pull_enb(gpio_table[i], 1);
		//配置引脚输出低电平
		nxp_soc_gpio_set_out_value(gpio_table[i], PAD_LEVEL_LOW);
	}
	return 0;

err_gpio_request:
	for (i -= 1; i >= 0; i--)
		gpio_free(gpio_table[i]);
	return err;

	return 0;
}

static int dev_release(struct inode *inode, struct file *filp)
{
	//获取设备结构体
	struct dc_motor *dev = container_of(filp->private_data, 
							struct dc_motor, misc);
	int i = 0;

	dc_motor_set_rate(dev, 0x00);
	open_flag = 0;
	/*
	 *释放IO Resource,和申请顺序相反,遵循先申请后释放
	 * */
	for(i = GPIO_NUM - 1; i >= 0; i--) {
		//关闭设备
		dev_reset(i, DEVICE_OFF);
		gpio_free(gpio_table[i]);	
	}

	return 0;
}

/*
 *	设备操作集，根据需求填充
 * */
static struct file_operations dev_fops = {
	.owner			= THIS_MODULE,
	.open			= dev_open,
	.release		= dev_release,
	.unlocked_ioctl	= dev_ioctl,
};

static int dev_probe(struct i2c_client *client, 
		const struct i2c_device_id *id)
{
	int err = -1;
	struct dc_motor *dev;
	LOGI("<%s> probe\n", DEVICE_NAME);
	//检查IIC设备的功能
	if (!i2c_check_functionality(client->adapter, I2C_FUNC_I2C))
		return -ENODEV;

	dev = kzalloc(sizeof(struct dc_motor), GFP_KERNEL);
	if (!dev)
		return -ENOMEM;
	/*
	 *	miscdevice init
	 * */
	dev->misc.minor = MISC_DYNAMIC_MINOR;
	dev->misc.name = DEVICE_NAME;
	dev->misc.fops = &dev_fops;

	dev->client = client;
	i2c_set_clientdata(client, dev);


	err = misc_register(&dev->misc);
	if (err)
		goto err;

	LOGI("<%s-minor(%d)> miscdevice register successfully\n",
			DEVICE_NAME, dev->misc.minor);
	return 0;	

err:
	kfree(dev);
	return err;
}

static int dev_remove(struct i2c_client *client)
{
	struct dc_motor *dev = i2c_get_clientdata(client);
	
	//取消工作队列
	misc_deregister(&dev->misc);
	i2c_set_clientdata(client, NULL);
	kfree(dev);

	return 0;
}
#if 0
/*
 *	i2c device info
 * */
#define DC_MOTOR_I2C_BUS		(2)
static struct i2c_board_info zlg7290_i2c_bdi = {
	I2C_BOARD_INFO(DEVICE_NAME, 0x4D),
};
#endif
static const struct i2c_device_id dev_id[] = {
	{DEVICE_NAME, 0},
	{ },
};
MODULE_DEVICE_TABLE(i2c, dev_id);
/*
 *	i2c driver info	
 * */
static struct i2c_driver zlg7290_driver = {
	.driver		= {
		.name	= DEVICE_NAME,
		.owner	= THIS_MODULE,
	},
	.probe		= dev_probe,
	.remove		= dev_remove,
	.id_table	= dev_id,
};


/*
 *Driver Init
 * */
static int __init i2c_module_init(void)
{
#if 0
	struct i2c_adapter *adap;

	//获取一个适配器
	adap = i2c_get_adapter(DC_MOTOR_I2C_BUS);	
	if (!adap)
		return -ENODEV;

	/*
	 * 注册i2c device：zlg7290
	 * */
	client = i2c_new_device(adap, &zlg7290_i2c_bdi);
	LOGI("<%s-device> register successfully\n", DEVICE_NAME);
#endif
	return i2c_add_driver(&zlg7290_driver);

}

module_init(i2c_module_init);

/*
 *Driver Exit
 * */
static void __exit i2c_module_exit(void)
{
#if 0
	/*
	 * 注销i2c device：zlg7290
	 * */
	i2c_unregister_device(client);
#endif
	i2c_del_driver(&zlg7290_driver);
	LOGI("<%s> exit successfully\n", DEVICE_NAME);
}

module_exit(i2c_module_exit);

