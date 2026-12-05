// karabas: stub of the MTS-ESP client (no microtuning master in the reference build)
#pragma once
struct MTSClient {};
static inline bool MTS_HasMaster(MTSClient *) { return false; }
static inline double MTS_NoteToFrequency(MTSClient *, char note, char) { return 440.0; }
static inline void MTS_DeregisterClient(MTSClient *) {}
