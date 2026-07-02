#ifndef AKSUM_OPTIMIZER_H
#define AKSUM_OPTIMIZER_H

#include "ir/ir.h"

// Satisfies the optimizer header requirement layout included by main.c
void ir_optimize(IRModule* module, int level);

#endif
