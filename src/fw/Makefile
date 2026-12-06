# The firmware of the DX7 core: rv32im on VexRiscv (the board, Verilator) and the ISS (src/sim/iss).
#   make        -> ../../build/rv32/dx7.elf / dx7.bin
# Run with nice / -j 3 (the CPU limit of builds).
BUILD   := ../../build
XPACK   ?= $(HOME)/opt/xpack-riscv-none-elf-gcc-15.2.0-1/bin
CROSS   := $(XPACK)/riscv-none-elf-
ARCH    ?= rv32im_zicsr
OPT     ?= -O2
CC      := $(CROSS)gcc -march=$(ARCH) -mabi=ilp32 -mstrict-align   # VexRiscv traps on misaligned accesses
CFLAGS  := $(OPT) -g -Wall -Wno-unused-function -DKG_RV32 -Icompat_rv32 -Ifatfs -I. -ffunction-sections -fdata-sections
LDFLAGS := -nostartfiles -Wl,--gc-sections -T link.ld -Wl,-Map,$(BUILD)/rv32/dx7.map
SRC     := main.c ui.c ui_main.c ui_perf.c ui_voice.c ui_algo.c ui_lib.c dx7_perf.c dx7_tg.c dx7_filter.c dx7_note.c dx7_mod.c gfx.c kg_rv32.c kg_board.c kg_trap.c syscalls.c kg_fs.c kg_sd.c kg_diskio.c fatfs/ff.c fatfs/ffunicode.c
OD      := $(BUILD)/rv32/obj
OBJ     := $(addprefix $(OD)/,$(SRC:.c=.o))

all rv32: $(BUILD)/rv32/dx7.bin

$(OD)/%.o: %.c *.h font/*.h fatfs/*.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c -o $@ $<
$(OD)/crt0.o: crt0.S
	@mkdir -p $(dir $@)
	$(CC) -c -o $@ $<
$(BUILD)/rv32/dx7.elf: $(OD)/crt0.o $(OBJ) link.ld
	$(CC) $(LDFLAGS) -o $@ $(OD)/crt0.o $(OBJ) -lm
	$(CROSS)size $@
$(BUILD)/rv32/dx7.bin: $(BUILD)/rv32/dx7.elf
	$(CROSS)objcopy -O binary $< $@

clean:
	rm -rf $(BUILD)/rv32

.PHONY: all rv32 clean
