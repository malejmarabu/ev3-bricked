/*
 * main.c
 */

#include <stdbool.h>
#include <stdint.h>

#include <pru_rpmsg.h>
#include <pru_virtio_config.h>

#include <am18xx/pru_ctrl.h>
#include <am18xx/pru_intc.h>
#include <am18xx/sys_gpio.h>
#include <am18xx/sys_timer.h>

#include "resource_table.h"

#define EV3_PRU_MOTOR_CODE
#include "ev3_pru_motor.h"

/* from Linux */

#define EV3_PRU_TACHO_RING_BUF_SIZE 256 /* must be power of 2! */

enum ev3_pru_tacho_msg_type {
	/* Host >< PRU: request memory map address of ring buffer data */
	EV3_PRU_TACHO_MSG_DATA_ADDR,
};

struct ev3_pru_tacho_msg {
	uint32_t type;
	uint32_t value;
};

enum ev3_pru_tacho {
	EV3_PRU_TACHO_A,
	EV3_PRU_TACHO_B,
	EV3_PRU_TACHO_C,
	EV3_PRU_TACHO_D,
	NUM_EV3_PRU_TACHO
};

enum ev3_pru_pwm {
	EV3_PRU_PWM_0,
	EV3_PRU_PWM_1,
	EV3_PRU_PWM_2,
	EV3_PRU_PWM_3,
	NUM_EV3_PRU_PWM
};

struct ev3_pru_tacho_remote_data {
	uint32_t position[NUM_EV3_PRU_TACHO][EV3_PRU_TACHO_RING_BUF_SIZE];
	uint32_t timestamp[NUM_EV3_PRU_TACHO][EV3_PRU_TACHO_RING_BUF_SIZE];
	uint32_t head[NUM_EV3_PRU_TACHO];
	uint8_t pwm[NUM_EV3_PRU_PWM];
};

/* end Linux */

enum direction {
	REVERSE = -1,
	UNKNOWN = 0,
	FORWARD = 1
};

// This starts at 8K into the 128K shared RAM on the SOC - the soft-UART driver uses the first 8K
#define REMOTE_DATA_ADDR 0x80002000
#define REMOTE_DATA (*(struct ev3_pru_tacho_remote_data *)(REMOTE_DATA_ADDR))

// system events to/from ARM

// PRU0
//#define HOST_INT	(uint32_t)(1 << 30)	// host interrupt 0
//#define EVENT_FROM_ARM	63
//#define EVENT_TO_ARM	62

// PRU1
#define HOST_INT	(uint32_t)(1 << 31)	// host interrupt 1
#define EVENT_FROM_ARM	61
#define EVENT_TO_ARM	60

volatile uint32_t register __R31;

// This is 512B (RPMSG_BUF_SIZE), so it won't fit in PRU RAM, so put it in shared RAM
#define payload ((void *)(REMOTE_DATA_ADDR + sizeof(struct ev3_pru_tacho_remote_data)))

// The motors come after it. The last
// part is only for the PRU, its own RAM is too small.
#define MOTORS (*(volatile struct ev3_pru_motors *)(REMOTE_DATA_ADDR + EV3_PRU_MOTORS_OFFSET))
#define MOTOR ((struct ev3_pru_motor *)(REMOTE_DATA_ADDR + 0x2600))

// Outputs of the motors: port A is eHRPWM1B, B is eHRPWM1A, C is APWM0 and D is APWM1. Linux has set them up.
#define EHRPWM1_TBPRD (*(volatile uint16_t *)0x01F0200A)
#define EHRPWM1_CMPA (*(volatile uint16_t *)0x01F02012)
#define EHRPWM1_CMPB (*(volatile uint16_t *)0x01F02014)
#define ECAP_PERIOD(n) (*(volatile uint32_t *)(0x01F06008 + ((uint32_t)(n) << 12)))
#define ECAP_COMPARE(n) (*(volatile uint32_t *)(0x01F06014 + ((uint32_t)(n) << 12)))	// used from the next period

#define INTA GPIO.IN_DATA45_bit.GP5P11	// GPIO 5[11]
#define INTB GPIO.IN_DATA45_bit.GP5P8	// GPIO 5[8]
#define INTC GPIO.IN_DATA45_bit.GP5P13	// GPIO 5[13]
#define INTD GPIO.IN_DATA67_bit.GP6P9	// GPIO 6[9]

#define DIRA GPIO.IN_DATA01_bit.GP0P4	// GPIO 0[4]
#define DIRB GPIO.IN_DATA23_bit.GP2P9	// GPIO 2[9]
#define DIRC GPIO.IN_DATA23_bit.GP3P14	// GPIO 3[14]
#define DIRD GPIO.IN_DATA23_bit.GP2P8	// GPIO 2[8]

#define TACHO_STATE(x) ((INT##x << 1) | DIR##x)

static uint8_t tacho_state[NUM_EV3_PRU_TACHO];
static uint32_t tacho_prev_timestamp[NUM_EV3_PRU_TACHO];
static uint32_t tacho_counts[NUM_EV3_PRU_TACHO];

static void update_tacho_state(enum ev3_pru_tacho idx, uint8_t new_state, uint32_t now)
{
	uint8_t current_state = tacho_state[idx] & 0x3;
	enum direction new_dir = UNKNOWN;
	uint32_t elapsed;

	switch (current_state) {
		case 0x0:
			if (new_state == 0x1) {
				new_dir = REVERSE;
			} else if (new_state == 0x2) {
				new_dir = FORWARD;
			}
			break;

		case 0x1:
			if (new_state == 0x3) {
				new_dir = REVERSE;
			} else if (new_state == 0x0) {
				new_dir = FORWARD;
			}
			break;

		case 0x3:
			if (new_state == 0x2) {
				new_dir = REVERSE;
			} else if (new_state == 0x1) {
				new_dir = FORWARD;
			}
			break;

		case 0x2:
			if (new_state == 0x0) {
				new_dir = REVERSE;
			} else if (new_state == 0x3) {
				new_dir = FORWARD;
			}
			break;
	}

	tacho_state[idx] = new_state;
	tacho_counts[idx] += new_dir;

	elapsed = now - tacho_prev_timestamp[idx];

	// if there was a change in count or if count hasn't changed for 50ms
	if (new_dir || elapsed > (50 * 1000000 * 3 / 125)) {
		uint32_t new_head = (REMOTE_DATA.head[idx] + 1) & (EV3_PRU_TACHO_RING_BUF_SIZE - 1);

		tacho_prev_timestamp[idx] = now;

		REMOTE_DATA.position[idx][new_head] = tacho_counts[idx];
		REMOTE_DATA.timestamp[idx][new_head] = now;
		REMOTE_DATA.head[idx] = new_head;
	}
}

static void update_pwm(enum ev3_pru_pwm pwm, uint8_t pwm_count, uint32_t gpio_flags)
{
	if (pwm_count < REMOTE_DATA.pwm[pwm]) {
		GPIO.SET_DATA67 = gpio_flags;
	}
	else {
		GPIO.CLR_DATA67 = gpio_flags;
	}
}

static void set_motor_power(uint8_t idx, uint32_t power)
{
	if (idx < 2) {
		uint16_t compare = ev3_pru_mul(power, EHRPWM1_TBPRD + 1) >> 16;

		if (idx) {
			EHRPWM1_CMPA = compare;
		} else {
			EHRPWM1_CMPB = compare;
		}
	} else {
		ECAP_COMPARE(idx - 2) = ev3_pru_mul(power, ECAP_PERIOD(idx - 2)) >> 16;
	}
}

static void update_motor(uint8_t idx, uint32_t now)
{
	struct ev3_pru_motor *motor = &MOTOR[idx];
	uint32_t old = motor->cmd.seq;
	uint32_t power = 0;
	short old_direction = motor->cmd.direction;

	if (MOTORS.cmd[idx].seq != old) {
		ev3_pru_motor_take(motor, &MOTORS.cmd[idx]);
	}
	if (motor->cmd.seq != old) {
		motor->time = now;
	} else {
		if (now - motor->time < EV3_PRU_MOTOR_TICK) {
			return;
		}
		motor->time += EV3_PRU_MOTOR_TICK;
		motor->cmd.ref += motor->cmd.step;
		if (motor->age < EV3_PRU_MOTOR_TIMEOUT && ++motor->age == EV3_PRU_MOTOR_TIMEOUT && motor->cmd.direction) {
			MOTORS.late++;
		}
	}

	if (motor->cmd.direction) {
		power = ev3_pru_motor_step(motor, tacho_counts[idx],
			ev3_pru_motor_speed(REMOTE_DATA.position[idx], REMOTE_DATA.timestamp[idx], REMOTE_DATA.head[idx], now));
	}
	// the output belongs to Linux when there is no direction, only the last power is taken away
	if (motor->cmd.direction || old_direction) {
		set_motor_power(idx, power);
	}
	MOTORS.state[idx].power = motor->cmd.direction < 0 ? -(int32_t)power : (int32_t)power;
	MOTORS.state[idx].ack = motor->cmd.seq;
}

static void init_motors(void)
{
	volatile uint32_t *word = (volatile uint32_t *)&MOTORS;
	uint8_t idx;

	// both parts, up to the end of the state of the PRU
	while (word < (volatile uint32_t *)&MOTOR[NUM_EV3_PRU_TACHO]) {
		*word++ = 0;
	}
	// nobody else clears the RAM of the PRU
	for (idx = 0; idx < NUM_EV3_PRU_TACHO; idx++) {
		tacho_counts[idx] = 0;
		tacho_prev_timestamp[idx] = 0;
	}
	tacho_state[EV3_PRU_TACHO_A] = TACHO_STATE(A);
	tacho_state[EV3_PRU_TACHO_B] = TACHO_STATE(B);
	tacho_state[EV3_PRU_TACHO_C] = TACHO_STATE(C);
	tacho_state[EV3_PRU_TACHO_D] = TACHO_STATE(D);
	MOTORS.magic = EV3_PRU_MOTOR_MAGIC;
}

int main(void)
{
	volatile uint8_t *status;
	struct pru_rpmsg_transport transport;
	uint16_t src, dst, len;
	uint8_t idx = 0;

	// Clear the status of the PRU-system event that the ARM will use to 'kick' us
	PRU_INTC.STATIDXCLR = EVENT_FROM_ARM;

	init_motors();

	// Wait until Linux gives us the OK that the driver is loaded
	status = &resource_table.rpmsg_vdev.status;
	while (!(*status & VIRTIO_CONFIG_S_DRIVER_OK));

	pru_virtqueue_init(&transport.virtqueue0, &resource_table.vring0, EVENT_TO_ARM, EVENT_FROM_ARM);
	pru_virtqueue_init(&transport.virtqueue1, &resource_table.vring1, EVENT_TO_ARM, EVENT_FROM_ARM);

	while (pru_rpmsg_channel(RPMSG_NS_CREATE, &transport, "ev3-tacho-rpmsg", 0) != PRU_RPMSG_SUCCESS);

	while (true) {
		// wait for the ARM to kick us
		while (!(__R31 & HOST_INT)) {
			uint32_t now = TIMER64P0.TIM34;
			uint8_t pwm_count;

			update_tacho_state(EV3_PRU_TACHO_A, TACHO_STATE(A), now);
			update_tacho_state(EV3_PRU_TACHO_B, TACHO_STATE(B), now);
			update_tacho_state(EV3_PRU_TACHO_C, TACHO_STATE(C), now);
			update_tacho_state(EV3_PRU_TACHO_D, TACHO_STATE(D), now);

			// this gives us a PWM period of 366Hz with a max duty
			// cycle of 256 counts (24MHz / 256 / 256)
			pwm_count = now >> 8;

			// update PWM outputs
			update_pwm(EV3_PRU_PWM_0, pwm_count, 1 << 13);	// LED0, GPIO 6[13]
			update_pwm(EV3_PRU_PWM_1, pwm_count, 1 << 7);	// LED1, GPIO 6[7]
			update_pwm(EV3_PRU_PWM_2, pwm_count, 1 << 14);	// LED2, GPIO 6[14]
			update_pwm(EV3_PRU_PWM_3, pwm_count, 1 << 12);	// LED3, GPIO 6[12]

			// only one motor at a time, so that no step of an encoder is missed
			update_motor(idx, now);
			idx = (idx + 1) & (NUM_EV3_PRU_TACHO - 1);
		}

		// clear the interrupt
		PRU_INTC.STATIDXCLR = EVENT_FROM_ARM;

		// Receive all available messages, multiple messages can be sent per kick
		while (pru_rpmsg_receive(&transport, &src, &dst, payload, &len) == PRU_RPMSG_SUCCESS) {
			struct ev3_pru_tacho_msg *msg = payload;

			switch (msg->type) {
			case EV3_PRU_TACHO_MSG_DATA_ADDR:
				msg->value = REMOTE_DATA_ADDR;
				pru_rpmsg_send(&transport, dst, src, msg, sizeof(*msg));
				break;
			}
		}
	}
}
