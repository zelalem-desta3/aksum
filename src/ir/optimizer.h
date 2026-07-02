#ifndef AKSUM_OPTIMIZER_H
#define AKSUM_OPTIMIZER_H

#include "ir.h"
#include <stdbool.h>

typedef struct {
    bool constant_folding;
    bool dead_code_elimination;
    bool strength_reduction;
    bool copy_propagation;
    bool algebraic_simplification;
    bool peephole_optimization;
} OptimizationFlags;

void ir_optimize(IRModule* module, OptimizationFlags* flags);

#endif
