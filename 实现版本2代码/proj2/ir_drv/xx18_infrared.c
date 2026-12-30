#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/miscdevice.h> 
#include <linux/fs.h> /*file_operations*/

#include <linux/gpio.h> /*gpio_*()*/
#include <asm-generic/ioctl.h>
#include <asm/uaccess.h> /*copy_from_user*/
#include <linux/interrupt.h> 
#include <linux/wait.h>
//nexell soc headers
#include <mach/platform.h>
#include <mach/devices.h> /*PAD_GPIO_*Need*/
#include <mach/soc.h>   /*设置gpio模式使用*/
/*
 *Description of This Driver
 * */
MODULE_LICENSE("GPL v2");
MODULE_DESCRIPTION("Driver for 6818M4's light_electric");
MODULE_AUTHOR("Farsight yanfa <support@farsight.com.cn>");
MODULE_VERSION("V1.0");

//关系到设备的名字 /dev/DEVICE_NAME
#define DEVICE_NAME	"infrared"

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

/**************************GPIO resource****************************/
/*
 *
 *  WSN	GPIO列表
 * 	GPIOC1 = PAD_GPIO_C + 6
 * 	LIGHT_E	:	GPIOC6
 * 	M4 GPIO列表
 * 	GPIOC24 = PAD_GPIO_C + 24 
 * 	INFRARED	:	GPIOC24
 * */
#define USED_GPIO   "GPIOC24"
static unsigned long gpio_table[] = {
	PAD_GPIO_C + 24,
};

#define GPIO_NUM (sizeof(gpio_table) / sizeof(unsigned int))
/****************************************************************/
/* 中断+超时轮询双模式：中断优先，100ms超时则直接读电平 */
#define INTERRUPT_MODE

/*
 *中断资源列表
 * */
#ifdef INTERRUPT_MODE
#define USED_IRQ	"GPIOC24"
static unsigned long interrupt_table[] = {
	IRQ_GPIO_C_START + 24,
};
//中断标志位
static int flag_irq = 0;
#endif

//定义并初始化等待队列
#ifdef INTERRUPT_MODE
DECLARE_WAIT_QUEUE_HEAD(waitp);
#endif

/*
 *中断处理函数
 * */
#ifdef INTERRUPT_MODE
irqreturn_t xx18_infrarce_irq_handler(int irqno, void *devid)
{
	LOGD("driver received irq successfully\n");
	flag_irq = 1;
	wake_up_interruptible(&waitp);
	return IRQ_HANDLED;	
}
#endif

/*
 *User Space open /dev/xxx
 * */
static int dev_open(struct inode *node, struct file *filp)
{
	int i = 0, err = 0;

	/*
	 * Request GPIO resource
	 * */
	for(i = 0; i < GPIO_NUM; i++) {
		err = gpio_request(gpio_table[i], USED_GPIO);
		if (err) {
			LOGE("Failed to request <%s's gpio :%s> errno = %d\n", 
					DEVICE_NAME, USED_GPIO, err);
			if (i > 0)
				goto err_gpio_request;

			return err;
		}
	}
	/*
	 * Init Used Gpio
	 */
	for (i = 0; i < GPIO_NUM; i++) {
		/* 关键：先把引脚切成GPIO功能，否则gpio_get_value读不到真实电平 */
		nxp_soc_gpio_set_io_func(gpio_table[i], NX_GPIO_PADFUNC_1);
		gpio_direction_input(gpio_table[i]);
		nxp_soc_gpio_set_io_pull_sel(gpio_table[i], 1);
		nxp_soc_gpio_set_io_pull_enb(gpio_table[i], 1);

	}

	/*
	 *Request IRQ resource
	 * */
#ifdef INTERRUPT_MODE
	err = request_irq(interrupt_table[0], xx18_infrarce_irq_handler, \
			IRQF_TRIGGER_RISING|IRQF_TRIGGER_FALLING, DEVICE_NAME, NULL);
	if (err) {
		LOGE("Failed to request <%s's irq> errno = %d\n", 
				DEVICE_NAME, err);
		goto  err_gpio_request;
	}
	LOGI("%s's irq<%ld> request successfully\n", DEVICE_NAME, interrupt_table[0]);
#endif

	return 0;

err_gpio_request:
	for(i -= 1; i >= 0; i--)
		gpio_free(gpio_table[i]);
	return err;
}
/*
 *User Space Close fd
 * */
static int dev_release(struct inode *node, struct file *filp)
{
	int i = 0;

#ifdef INTERRUPT_MODE
	free_irq(interrupt_table[0], NULL);
#endif
	/*
	 *释放IO Resource,和申请顺序相反,遵循先申请后释放
	 * */
	for(i = GPIO_NUM - 1; i >= 0; i--) {
		gpio_free(gpio_table[i]);	
	}

	return 0;
}
/*
 *ssize_t (*read) (struct file *, char __user *, size_t, loff_t *);
 */
static ssize_t dev_read(struct file *filp, 
			char *buf, size_t count, loff_t *fops)
{
	int data = -1;

#ifdef INTERRUPT_MODE
	/* 等中断，最多100ms；超时则照样读电平（轮询兜底） */
	wait_event_interruptible_timeout(waitp, flag_irq == 1, HZ / 10);
	flag_irq = 0;
	data = gpio_get_value(gpio_table[0]);
#else
	data = gpio_get_value(gpio_table[0]);
#endif
	if (copy_to_user(buf, &data, min(sizeof(data), count)))
		return -EFAULT;

	return min(sizeof(data), count);
}
/*
 * 	设备操作集，根据需要填充
 * */
static struct file_operations dev_fops = {
	.owner	= THIS_MODULE,
	.open	= dev_open,
	.release	= dev_release,
	.read	= dev_read,
};

/*
 *Define User's Misc Device 
 * */
static struct miscdevice misc = {
	.minor	= MISC_DYNAMIC_MINOR,
	.name	= DEVICE_NAME,
	.fops	= &dev_fops,
};
/*
 *Driver Init
 * */
static int __init gpio_module_init(void)
{
	int ret;
	/*
	 *将设备注册为一个杂项设备
	 * */
	ret = misc_register(&misc);
	LOGI("<%s,minor %d> init successfully\n", 
			DEVICE_NAME, misc.minor);
	return ret;
}

module_init(gpio_module_init);

/*
 *Driver Exit
 * */
static void __exit gpio_module_exit(void)
{
	/*
	 *删除杂项设备
	 * */
	misc_deregister(&misc);
	LOGI("<%s> exit successfully\n", 
			DEVICE_NAME);
}

module_exit(gpio_module_exit);


