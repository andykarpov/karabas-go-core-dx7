# the ISS (see iss.cpp) with the model of the engine
iss: iss.cpp sdcard.h dx7_emodel.o
	g++ -O2 -o $@ $< dx7_emodel.o
dx7_emodel.o: ../fw/dx7_emodel.c ../fw/dx7_engine.h
	gcc -O2 -c -o $@ $<


# Ф1: the SoC RTL (dx7_tb = dx7_soc + dx7_video) on the pin models of the SDRAM / SRAM: obj_rtl/tb_rtl
CORE ?= VexRiscv_16k2wd
MODS := ../../modules/rtl
RTL := dx7_tb.v ../rtl/dx7_soc.v ../rtl/dx7_engine.v ../rtl/spi_master.v ../rtl/dx7_sdram.v ../rtl/dx7_sram.v ../rtl/dx7_video.v ../rtl/vexriscv/$(CORE).v \
       $(MODS)/ctl/kg_sync.v
obj_rtl/tb_rtl: tb_rtl.cpp sdcard.h $(RTL)
	verilator --cc --exe --build -j 3 -O3 -Wno-fatal -Wno-lint -Wno-style -Wno-MULTIDRIVEN \
	  --top-module dx7_tb -Mdir obj_rtl -o tb_rtl \
	  -CFLAGS "-O2" -MAKEFLAGS "OPT_FAST=-O3 OPT_SLOW=-O1" $(RTL) tb_rtl.cpp >obj_rtl.log 2>&1 || { tail -20 obj_rtl.log; exit 1; }

# test_sdwrite.sh: files into / out of an exFAT image (the firmware's FatFs on the host)
fatimg: fatimg.c ../fw/fatfs/ff.c ../fw/fatfs/ffunicode.c ../fw/fatfs/ffconf.h
	$(CC) -O2 -I../fw/fatfs -o $@ fatimg.c ../fw/fatfs/ff.c ../fw/fatfs/ffunicode.c

