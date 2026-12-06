/* ui_algo.h - the picture of a DX7 algorithm (ui_algo.c) */
#pragma once
void algo_draw(int alg, int sel, int sw);   /* alg 0..31, sel the OP marked (1..6), sw the patch's op switches (byte 155) */
int algo_hit(int alg, int mx, int my);      /* the OP (1..6) at the point, 0 none */
