# EV3

ccflags-y += -I $(srctree)/drivers/lego/include

obj-$(CONFIG_LEGOEV3_BOARD)			+= ev3_board.o
obj-$(CONFIG_LEGOEV3_MOTORS)		+= legoev3_motor.o
obj-$(CONFIG_LEGOEV3_PORTS)			+= ev3_ports_core.o
obj-$(CONFIG_LEGOEV3_PORTS)			+= ev3_ports_in.o ev3_i2c.o
obj-$(CONFIG_LEGOEV3_PORTS)			+= ev3_ports_out.o ev3_pru_motors.o
obj-$(CONFIG_LEGOEV3_PRU)		+= ev3_pru.o
# sound driver is named slightly different so that it looks like other sound drivers
snd-legoev3-objs := legoev3_sound.o
obj-$(CONFIG_LEGOEV3_SOUND) += snd-legoev3.o
