// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#define CBASE_IMPLEMENT
#include "cbase.h"

#define CMETA_IMPLEMENT
#include "meta.h"
#include "csck.h"
#include "csck_tokens.c"
#include "csck_regions.c"
#include "csck_toplevel.c"
#include "csck_statements.c"
#include "csck_classify.c"
#include "csck_type_hints.c"
#include "csck_files.c"
#include "csck_includes.c"
#include "csck_config.c"
#include "csck_structure.c"
#include "csck_control.c"
#include "csck_pointer.c"
#include "csck_bounds.c"
#include "csck_status.c"
#include "csck_expression_style.c"
#include "csck_member_depth.c"
#include "csck_matrix_index.c"
#include "csck_layout.c"
#include "csck_string_literals.c"
#include "csck_calls.c"
#include "csck_declarations.c"
#include "csck_member_order.c"
#include "csck_single_use.c"
#include "csck_static_null.c"
#include "csck_wrap.c"
#include "csck_coverage.c"
#include "csck_rules.c"
#include "csck_cache.c"
#include "csck.c"

#if CC_CLANG
#pragma clang diagnostic pop
#endif

int
main(int argc, char **argv) {
    return csane_run(argc, argv);
}
