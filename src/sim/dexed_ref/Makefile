# Host reference renderer built from Dexed sources (upstream/dexed, GPL-3):
# EngineMkI + msfa (env.h defines ACCURATE_ENVELOPE).
DEX  = ../../../upstream/dexed/source
SRCS = dexed_ref.cpp mki_tu.cpp \
       $(addprefix $(DEX)/msfa/,dx7note.cc env.cc exp2.cc fm_core.cc fm_op_kernel.cc freqlut.cc lfo.cc pitchenv.cc sin.cc porta.cpp)
CXXFLAGS = -O2 -std=c++17 -Istub -I$(DEX) -I$(DEX)/msfa -w

dexed_ref: $(SRCS) stub/debugger/MemoryLogger.h stub/libMTSClient.h stub/Tunings.h
	nice -n 19 $(CXX) $(CXXFLAGS) -o $@ $(SRCS)

clean:
	rm -f ops_check mod_check porta_check filter_check *.o
	rm -f dexed_ref_n1
	rm -f dexed_ref

# dexed_ref_n1: the same with the block size N = 1 (LG_N = 0): envelope, LFO and
# pitch EG step every sample, as the RTL EGS does. Patched copy of the tree in
# ../../../build/dexed_n1 (symlinks, only msfa/synth.h rewritten).
N1 = ../../../build/dexed_n1
$(N1)/stamp: $(DEX)/msfa/synth.h
	rm -rf $(N1) && mkdir -p $(N1)/msfa $(N1)/engine
	for f in $(DEX)/msfa/*; do ln -s $$(realpath $$f) $(N1)/msfa/; done
	for f in $(DEX)/engine/*; do ln -s $$(realpath $$f) $(N1)/engine/; done
	ln -s $$(realpath $(DEX)/debugger) $(N1)/debugger
	rm $(N1)/msfa/synth.h && sed 's/const static int LG_N = 6;/const static int LG_N = 0;/' $(DEX)/msfa/synth.h > $(N1)/msfa/synth.h
	grep -q 'LG_N = 0;' $(N1)/msfa/synth.h && touch $@

dexed_ref_n1: $(N1)/stamp dexed_ref.cpp mki_tu.cpp
	nice -n 19 $(CXX) -O2 -std=c++17 -Istub -I$(N1) -I$(N1)/msfa -w -o $@ dexed_ref.cpp mki_tu.cpp \
	  $(addprefix $(N1)/msfa/,dx7note.cc env.cc exp2.cc fm_core.cc fm_op_kernel.cc freqlut.cc lfo.cc pitchenv.cc sin.cc porta.cpp)

# ops_check: the C model of the operators and envelopes against Dexed N = 1, bit for bit (src/sim/engine/dx7_ops.c)
ENG = ../engine
ops_check: $(N1)/stamp ops_check.cpp mki_tu.cpp $(ENG)/dx7_ops.c $(ENG)/dx7_ops.h $(ENG)/dx7_tables.h $(ENG)/dx7_egs.c $(ENG)/dx7_egs.h $(ENG)/dx7_egs_tab.h $(ENG)/dx7_freq.c $(ENG)/dx7_freq.h $(ENG)/dx7_freq_tab.h ../../fw/dx7_note.c ../../fw/dx7_note.h ../../fw/dx7_note_tab.h $(ENG)/dx7_eng.c $(ENG)/dx7_eng.h ../../fw/dx7_engine.h
	nice -n 19 $(CC) -O2 -std=c99 -Wall -c -o ops_model.o $(ENG)/dx7_ops.c
	nice -n 19 $(CC) -O2 -std=c99 -Wall -c -o egs_model.o $(ENG)/dx7_egs.c
	nice -n 19 $(CC) -O2 -std=c99 -Wall -c -o freq_model.o $(ENG)/dx7_freq.c
	nice -n 19 $(CC) -O2 -std=c99 -Wall -c -o note_fw.o ../../fw/dx7_note.c
	nice -n 19 $(CC) -O2 -std=c99 -Wall -c -o eng_model.o $(ENG)/dx7_eng.c
	nice -n 19 $(CC) -O2 -std=c99 -Wall -c -o filt_model.o $(ENG)/dx7_filt.c
	nice -n 19 $(CXX) -O2 -std=c++17 -Dprivate=public -Istub -I$(N1) -I$(N1)/msfa -w -o $@ ops_check.cpp mki_tu.cpp ops_model.o egs_model.o freq_model.o note_fw.o eng_model.o filt_model.o \
	  $(addprefix $(N1)/msfa/,dx7note.cc env.cc exp2.cc fm_core.cc fm_op_kernel.cc freqlut.cc lfo.cc pitchenv.cc sin.cc porta.cpp)

# porta_check: the firmware's portamento (src/fw/dx7_tg.c) against Synth_Dexed's per block glide, bit for bit
porta_check: porta_check.c ../../fw/dx7_tg.c ../../fw/dx7_tg.h ../../fw/dx7_note.c ../../fw/dx7_mod.c
	nice -n 19 $(CC) -O2 -std=gnu99 -Wall -Wno-unused-function -I../../fw -o $@ porta_check.c ../../fw/dx7_tg.c ../../fw/dx7_note.c ../../fw/dx7_mod.c -lm

# mod_check: the firmware's modulation (src/fw/dx7_mod.c) against Dexed N = 64 (the stock tree), bit for bit
mod_check: mod_check.cpp mki_tu.cpp ../../fw/dx7_mod.c ../../fw/dx7_mod.h ../../fw/dx7_mod_tab.h
	nice -n 19 $(CC) -O2 -std=c99 -Wall -c -o mod_fw.o ../../fw/dx7_mod.c
	nice -n 19 $(CXX) $(CXXFLAGS) -Dprivate=public -Dprotected=public -o $@ mod_check.cpp mki_tu.cpp mod_fw.o \
	  $(addprefix $(DEX)/msfa/,dx7note.cc env.cc exp2.cc fm_core.cc fm_op_kernel.cc freqlut.cc lfo.cc pitchenv.cc sin.cc porta.cpp)

# filter_check: the TG filter's C model (src/sim/engine/dx7_filt.c) against Synth_Dexed's PluginFx in float (Ф6-3)
filter_check: filter_check.c $(ENG)/dx7_filt.c $(ENG)/dx7_filt.h $(ENG)/dx7_filt_prog.h ../../fw/dx7_filter.c ../../fw/dx7_filter.h
	nice -n 19 $(CC) -O2 -std=gnu99 -Wall -o $@ filter_check.c $(ENG)/dx7_filt.c ../../fw/dx7_filter.c -lm
