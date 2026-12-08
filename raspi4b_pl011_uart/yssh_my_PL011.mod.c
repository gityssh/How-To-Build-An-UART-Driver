#include <linux/module.h>
#include <linux/export-internal.h>
#include <linux/compiler.h>

MODULE_INFO(name, KBUILD_MODNAME);

__visible struct module __this_module
__section(".gnu.linkonce.this_module") = {
	.name = KBUILD_MODNAME,
	.init = init_module,
#ifdef CONFIG_MODULE_UNLOAD
	.exit = cleanup_module,
#endif
	.arch = MODULE_ARCH_INIT,
};



static const struct modversion_info ____versions[]
__used __section("__versions") = {
	{ 0x6516d94b, "__amba_driver_register" },
	{ 0xdb760f52, "__kfifo_free" },
	{ 0x037a0cba, "kfree" },
	{ 0x99fd4140, "amba_driver_unregister" },
	{ 0x34db050b, "_raw_spin_lock_irqsave" },
	{ 0xa65c6def, "alt_cb_patch_nops" },
	{ 0xd35cce70, "_raw_spin_unlock_irqrestore" },
	{ 0xe8f81d87, "nonseekable_open" },
	{ 0x0296695f, "refcount_warn_saturate" },
	{ 0xdcb764ad, "memset" },
	{ 0x89940875, "mutex_lock_interruptible" },
	{ 0xfe487975, "init_wait_entry" },
	{ 0x01000e51, "schedule" },
	{ 0x8c26d495, "prepare_to_wait_event" },
	{ 0x92540fbf, "finish_wait" },
	{ 0x3213f038, "mutex_unlock" },
	{ 0x281823c5, "__kfifo_out_peek" },
	{ 0x6cbbfc54, "__arch_copy_to_user" },
	{ 0x13d0adf7, "__kfifo_out" },
	{ 0xf0fdf6cb, "__stack_chk_fail" },
	{ 0x92997ed8, "_printk" },
	{ 0xe2964344, "__wake_up" },
	{ 0x4dfa8d4b, "mutex_lock" },
	{ 0x24021414, "device_destroy" },
	{ 0xf57a62f1, "class_destroy" },
	{ 0xf6d47c40, "cdev_del" },
	{ 0x6091b333, "unregister_chrdev_region" },
	{ 0xc1514a3b, "free_irq" },
	{ 0xb6e6d99d, "clk_disable" },
	{ 0xb077e70a, "clk_unprepare" },
	{ 0x39aa039d, "_dev_info" },
	{ 0x74e663c6, "kmalloc_caches" },
	{ 0x6ebb5729, "__kmalloc_cache_noprof" },
	{ 0xcefb0c9f, "__mutex_init" },
	{ 0xd9a5ea54, "__init_waitqueue_head" },
	{ 0x139f2189, "__kfifo_alloc" },
	{ 0x3e4968a6, "_dev_err" },
	{ 0xffedacbf, "devm_ioremap_resource" },
	{ 0xb4cdd826, "devm_clk_get" },
	{ 0x7c9a7371, "clk_prepare" },
	{ 0x815588a6, "clk_enable" },
	{ 0x556e4390, "clk_get_rate" },
	{ 0x92d5838e, "request_threaded_irq" },
	{ 0xe3ec2f2b, "alloc_chrdev_region" },
	{ 0x83d9de5c, "cdev_init" },
	{ 0xb2730d06, "cdev_add" },
	{ 0x6c66ac6d, "class_create" },
	{ 0x434998eb, "device_create" },
	{ 0x8427cc7b, "_raw_spin_lock_irq" },
	{ 0x4b750f53, "_raw_spin_unlock_irq" },
	{ 0x12a4e128, "__arch_copy_from_user" },
	{ 0xf23fcb99, "__kfifo_in" },
	{ 0xb29f6a64, "___ratelimit" },
	{ 0xfe0a4e54, "noop_llseek" },
	{ 0x150028cc, "module_layout" },
};

MODULE_INFO(depends, "");

MODULE_ALIAS("amba:d???41011");

MODULE_INFO(srcversion, "DE90D6E99B9927BFF3E4B4F");
