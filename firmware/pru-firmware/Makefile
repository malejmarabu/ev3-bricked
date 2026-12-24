# Top-level Makefile for PRU firmware
PRU_CGT ?= /usr/share/ti/cgt-pru

all:
	@$(MAKE) -C ev3-pru1 PRU_CGT=$(PRU_CGT)

clean:
	@$(MAKE) -C ev3-pru1 clean PRU_CGT=$(PRU_CGT)

.PHONY: all clean
