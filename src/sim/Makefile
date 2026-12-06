# the ISS (see iss.cpp) with the model of the engine
ENGM := engine/dx7_eng.c engine/dx7_filt.c engine/dx7_ops.c engine/dx7_egs.c engine/dx7_freq.c engine/dx7_reverb.c
ENGO := $(patsubst engine/%.c,obj_eng/%.o,$(ENGM))
obj_eng/%.o: engine/%.c $(wildcard engine/*.h) ../fw/dx7_engine.h
	@mkdir -p obj_eng
	gcc -O2 -std=c99 -Wall -c -o $@ $<
iss: iss.cpp sdcard.h dx7_emodel.o $(ENGO)
	g++ -O2 -o $@ $< dx7_emodel.o $(ENGO)
dx7_emodel.o: ../fw/dx7_emodel.c ../fw/dx7_engine.h engine/dx7_eng.h
	gcc -O2 -c -o $@ $<


# Ф1: the SoC RTL (dx7_tb = dx7_soc + dx7_video) on the pin models of the SDRAM / SRAM: obj_rtl/tb_rtl
CORE ?= VexRiscv_16k2wd
MODS := ../../modules/rtl
RTL := dx7_tb.v ../rtl/dx7_soc.v ../rtl/dx7_engine.v ../rtl/dx7_reverb.v ../rtl/dx7_fm.v ../rtl/dx7_fm_rom.v ../rtl/spi_master.v ../rtl/dx7_sdram.v ../rtl/dx7_sram.v ../rtl/dx7_video.v ../rtl/vexriscv/$(CORE).v \
       $(MODS)/ctl/kg_sync.v
obj_rtl/tb_rtl: tb_rtl.cpp sdcard.h $(RTL) ../rtl/dx7_filt_prog.vh engine/dx7_reverb.c engine/dx7_reverb.h
	verilator --cc --exe --build -j 3 -O3 -Wno-fatal -Wno-lint -Wno-style -Wno-MULTIDRIVEN \
	  --top-module dx7_tb +incdir+../rtl -Mdir obj_rtl -o tb_rtl \
	  -CFLAGS "-O2 -I$(CURDIR)" -MAKEFLAGS "OPT_FAST=-O3 OPT_SLOW=-O1" $(RTL) tb_rtl.cpp $(CURDIR)/engine/dx7_reverb.c >obj_rtl.log 2>&1 || { tail -20 obj_rtl.log; exit 1; }

# test_sdwrite.sh: files into / out of an exFAT image (the firmware's FatFs on the host)
fatimg: fatimg.c ../fw/fatfs/ff.c ../fw/fatfs/ffunicode.c ../fw/fatfs/ffconf.h
	$(CC) -O2 -I../fw/fatfs -o $@ fatimg.c ../fw/fatfs/ff.c ../fw/fatfs/ffunicode.c


# Ф2: the RTL FM engine against its C model on a random command tape: obj_fm/tb_fm [samples] [seed]
ENG := engine/dx7_eng.c engine/dx7_filt.c engine/dx7_ops.c engine/dx7_egs.c engine/dx7_freq.c ../fw/dx7_note.c ../fw/dx7_filter.c
obj_fm/tb_fm: tb_fm.cpp ../rtl/dx7_fm.v ../rtl/dx7_fm_rom.v ../rtl/dx7_filt_prog.vh $(ENG) $(wildcard engine/*.h) ../fw/dx7_engine.h ../fw/dx7_note.h
	nice -n 19 verilator --cc --exe --build -j 3 -O3 -Wno-fatal -Wno-lint -Wno-style \
	  --top-module dx7_fm +incdir+../rtl -Mdir obj_fm -o tb_fm -CFLAGS "-O2 -I$(CURDIR) -I$(CURDIR)/engine" \
	  -MAKEFLAGS "OPT_FAST=-O3 OPT_SLOW=-O1" ../rtl/dx7_fm.v ../rtl/dx7_fm_rom.v tb_fm.cpp \
	  $(addprefix $(CURDIR)/,$(ENG)) >obj_fm.log 2>&1 || { tail -20 obj_fm.log; exit 1; }

# Ф3: the RTL reverb against its C model on an SDRAM slave: obj_rvb/tb_rvb [samples] [seed] [clocks per sample]
obj_rvb/tb_rvb: tb_rvb.cpp ../rtl/dx7_reverb.v engine/dx7_reverb.c engine/dx7_reverb.h
	nice -n 19 verilator --cc --exe --build -j 3 -O3 -Wno-fatal -Wno-lint -Wno-style \
	  --top-module dx7_reverb -Mdir obj_rvb -o tb_rvb -CFLAGS "-O2 -I$(CURDIR)/engine" \
	  -MAKEFLAGS "OPT_FAST=-O3 OPT_SLOW=-O1" ../rtl/dx7_reverb.v tb_rvb.cpp \
	  $(CURDIR)/engine/dx7_reverb.c >obj_rvb.log 2>&1 || { tail -20 obj_rvb.log; exit 1; }
