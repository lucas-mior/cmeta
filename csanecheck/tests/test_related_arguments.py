#!/usr/bin/env python3
"""Standalone regressions for FMT-RELATED-ARGS conventions."""

from pathlib import Path
import re
import subprocess
import tempfile
import unittest


CSANE = Path(__file__).resolve().parents[2] / "bin" / "csanecheck"


class RelatedArgumentsTests(unittest.TestCase):
    def test_related_arguments(self):
        cases = {
            "n_prefix_shared_first_line": (
                "    work(prefix, properties,\n"
                "         nproperties);\n", [3]),
            "n_prefix_shared_second_line": (
                "    work(prefix,\n"
                "         properties,\n"
                "         nproperties, tail);\n", [4]),
            "address_of_shared_first_line": (
                "    work(prefix, &properties,\n"
                "         &nproperties);\n", [3]),
            "address_of_shared_second_line": (
                "    work(prefix,\n"
                "         &properties,\n"
                "         &nproperties, tail);\n", [4]),
            "mixed_address_of": (
                "    work(prefix, properties,\n"
                "         &nproperties);\n", [3]),
            "n_prefix_same_line": (
                "    work(prefix, properties, nproperties);\n", []),
            "address_of_same_line": (
                "    work(prefix, &properties, &nproperties);\n", []),
            "n_prefix_one_argument_per_line": (
                "    work(prefix,\n"
                "         properties,\n"
                "         nproperties);\n", [4]),
            "address_of_one_argument_per_line": (
                "    work(prefix,\n"
                "         &properties,\n"
                "         &nproperties);\n", [4]),
            "two_arguments": (
                "    work(properties,\n"
                "         nproperties);\n", [3]),
            "cystemas_example": (
                "    status = cy_fit_declaration_property_schema(kind, &prefix,\n"
                "                                                &properties,\n"
                "                                                &nproperties);\n",
                [4]),
            "pair_80_columns": (
                "    work_with_a_very_long_function_name_for_a_boundary(prefix,\n"
                "                                                       properties,\n"
                "                                                       nproperties);\n", [4]),
            "pair_81_columns": (
                "    work_with_a_very_long_function_name_for_a_boundaryx(prefix,\n"
                "                                                        properties,\n"
                "                                                        nproperties);\n", []),
            "pair_with_comment_between": (
                "    work(prefix,\n"
                "         properties, // explanatory comment\n"
                "         nproperties);\n", []),
            "existing_len_pair": (
                "    work(prefix, properties,\n"
                "         properties_len);\n", [3]),
            "existing_len_pair_with_address_of": (
                "    work(prefix, &properties,\n"
                "         &properties_len);\n", [3]),
            "member_len_pair": (
                "    work(prefix, spec->name,\n"
                "         spec->name_len);\n", [3]),
            "dot_member_pair": (
                "    work(prefix, spec.name,\n"
                "         spec.name_len);\n", [3]),
            "nested_member_count_pair": (
                "    work(prefix, sys->config.inputs,\n"
                "         sys->config.ninputs);\n", [3]),
            "member_address_pair": (
                "    work(prefix, &spec->name,\n"
                "         &spec->name_len);\n", [3]),
            "member_pair_joined": (
                "    work(prefix, spec->name, spec->name_len);\n", []),
            "member_pair_different_owners": (
                "    work(prefix, a->name,\n"
                "         b->name_len);\n", []),
            "member_pair_different_paths": (
                "    work(prefix, a->first.name,\n"
                "         a->second.name_len);\n", []),
            "member_pair_different_operators": (
                "    work(prefix, a->name,\n"
                "         a.name_len);\n", []),
            "member_pair_indexed_expression": (
                "    work(prefix, items[i].name,\n"
                "         items[i].name_len);\n", []),
            "member_pair_too_wide": (
                "    work_with_a_very_long_function_name_for_a_boundary(prefix,\n"
                "                                                       holder->name,\n"
                "                                                       holder->name_len);\n",
                []),
            "existing_xy_pair": (
                "    work(prefix, axis_x,\n"
                "         axis_y);\n", [3]),
            "existing_width_height_pair": (
                "    work(prefix, box_width,\n"
                "         box_height);\n", [3]),
            "start_stop_pair": (
                "    work(prefix, start,\n"
                "         stop);\n", [3]),
            "start_stop_separate_lines": (
                "    work(prefix,\n"
                "         &start,\n"
                "         &stop);\n", [4]),
            "start_stop_joined": (
                "    work(prefix, start, stop);\n", []),
            "start_stop_suffix_word": (
                "    work(prefix, body_start,\n"
                "         body_stop);\n", [3]),
            "start_stop_prefix_word": (
                "    work(prefix, start_token,\n"
                "         stop_token);\n", [3]),
            "start_stop_middle_word": (
                "    work(prefix, a_start_b,\n"
                "         a_stop_b);\n", [3]),
            "start_stop_repeated_word": (
                "    work(prefix, start_start,\n"
                "         start_stop);\n", [3]),
            "start_stop_members": (
                "    work(prefix, range->start,\n"
                "         range->stop);\n", [3]),
            "start_stop_different_owners": (
                "    work(prefix, a->start,\n"
                "         b->stop);\n", []),
            "start_stop_different_prefix": (
                "    work(prefix, a_start,\n"
                "         b_stop);\n", []),
            "start_stop_different_suffix": (
                "    work(prefix, start_a,\n"
                "         stop_b);\n", []),
            "start_stop_not_whole_words": (
                "    work(prefix, restart,\n"
                "         restop);\n", []),
            "start_stop_longer_words": (
                "    work(prefix, started,\n"
                "         stoped);\n", []),
            "stop_start_reversed": (
                "    work(prefix, stop,\n"
                "         start);\n", []),
            "start_end_pair": (
                "    work(prefix, start,\n"
                "         end);\n", [3]),
            "start_end_separate_lines": (
                "    work(prefix,\n"
                "         &start,\n"
                "         &end);\n", [4]),
            "start_end_joined": (
                "    work(prefix, start, end);\n", []),
            "start_end_suffix_word": (
                "    work(prefix, body_start,\n"
                "         body_end);\n", [3]),
            "start_end_prefix_word": (
                "    work(prefix, start_token,\n"
                "         end_token);\n", [3]),
            "start_end_middle_word": (
                "    work(prefix, a_start_b,\n"
                "         a_end_b);\n", [3]),
            "start_end_repeated_word": (
                "    work(prefix, start_start,\n"
                "         start_end);\n", [3]),
            "start_end_members": (
                "    work(prefix, range->start,\n"
                "         range->end);\n", [3]),
            "start_end_different_owners": (
                "    work(prefix, a->start,\n"
                "         b->end);\n", []),
            "start_end_different_prefix": (
                "    work(prefix, a_start,\n"
                "         b_end);\n", []),
            "start_end_different_suffix": (
                "    work(prefix, start_a,\n"
                "         end_b);\n", []),
            "start_end_not_whole_words": (
                "    work(prefix, restart,\n"
                "         reend);\n", []),
            "start_end_longer_words": (
                "    work(prefix, started,\n"
                "         ended);\n", []),
            "end_start_reversed": (
                "    work(prefix, end,\n"
                "         start);\n", []),
            "num_den_pair": (
                "    work(prefix, num,\n"
                "         den);\n", [3]),
            "num_den_separate_lines": (
                "    work(prefix,\n"
                "         &num,\n"
                "         &den);\n", [4]),
            "num_den_joined": (
                "    work(prefix, num, den);\n", []),
            "num_den_prefix_word": (
                "    work(prefix, num_scale,\n"
                "         den_scale);\n", [3]),
            "num_den_suffix_word": (
                "    work(prefix, tf_num,\n"
                "         tf_den);\n", [3]),
            "num_den_middle_word": (
                "    work(prefix, a_num_b,\n"
                "         a_den_b);\n", [3]),
            "num_den_members": (
                "    work(prefix, tf->num,\n"
                "         tf->den);\n", [3]),
            "num_den_different_suffix": (
                "    work(prefix, num_a,\n"
                "         den_b);\n", []),
            "num_den_different_owners": (
                "    work(prefix, a->num,\n"
                "         b->den);\n", []),
            "num_den_not_whole_words": (
                "    work(prefix, xnum,\n"
                "         xden);\n", []),
            "num_den_reversed": (
                "    work(prefix, den,\n"
                "         num);\n", []),
            "numerator_denominator_pair": (
                "    work(prefix, numerator,\n"
                "         denominator);\n", [3]),
            "numerator_denominator_separate_lines": (
                "    work(prefix,\n"
                "         &numerator,\n"
                "         &denominator);\n", [4]),
            "numerator_denominator_joined": (
                "    work(prefix, numerator, denominator);\n", []),
            "numerator_denominator_prefix_word": (
                "    work(prefix, numerator_scale,\n"
                "         denominator_scale);\n", [3]),
            "numerator_denominator_suffix_word": (
                "    work(prefix, tf_numerator,\n"
                "         tf_denominator);\n", [3]),
            "numerator_denominator_middle_word": (
                "    work(prefix, a_numerator_b,\n"
                "         a_denominator_b);\n", [3]),
            "numerator_denominator_members": (
                "    work(prefix, tf->numerator,\n"
                "         tf->denominator);\n", [3]),
            "numerator_denominator_different_suffix": (
                "    work(prefix, numerator_a,\n"
                "         denominator_b);\n", []),
            "numerator_denominator_different_owners": (
                "    work(prefix, a->numerator,\n"
                "         b->denominator);\n", []),
            "numerator_denominator_not_whole_words": (
                "    work(prefix, xnumerator,\n"
                "         xdenominator);\n", []),
            "numerator_denominator_reversed": (
                "    work(prefix, denominator,\n"
                "         numerator);\n", []),
            "num_denominator_mixed": (
                "    work(prefix, num,\n"
                "         denominator);\n", []),
            "rtol_atol_pair": (
                "    work(prefix, rtol,\n"
                "         atol);\n", [3]),
            "rtol_atol_separate_lines": (
                "    work(prefix,\n"
                "         &rtol,\n"
                "         &atol);\n", [4]),
            "rtol_atol_joined": (
                "    work(prefix, rtol, atol);\n", []),
            "rtol_atol_prefix_word": (
                "    work(prefix, rtol_x0,\n"
                "         atol_x0);\n", [3]),
            "rtol_atol_suffix_word": (
                "    work(prefix, ode_rtol,\n"
                "         ode_atol);\n", [3]),
            "rtol_atol_members": (
                "    work(prefix, opts->rtol,\n"
                "         opts->atol);\n", [3]),
            "rtol_atol_different_suffix": (
                "    work(prefix, rtol_a,\n"
                "         atol_b);\n", []),
            "rtol_atol_different_owners": (
                "    work(prefix, a->rtol,\n"
                "         b->atol);\n", []),
            "rtol_atol_not_whole_words": (
                "    work(prefix, xrtol,\n"
                "         xatol);\n", []),
            "rtol_atol_reversed": (
                "    work(prefix, atol,\n"
                "         rtol);\n", []),
            "nrows_ncols_pair": (
                "    work(prefix, nrows,\n"
                "         ncols);\n", [3]),
            "nrows_ncols_members_shared_lines": (
                "    *value = cy_time_sample_values(data->time, data->values, data->nrows,\n"
                "                                   data->ncols, column, t, semantics, NULL);\n",
                [3]),
            "nrows_ncols_separate_lines": (
                "    work(prefix,\n"
                "         &nrows,\n"
                "         &ncols);\n", [4]),
            "nrows_ncols_joined": (
                "    work(prefix, nrows, ncols);\n", []),
            "nrows_ncols_prefix_word": (
                "    work(prefix, nrows_a,\n"
                "         ncols_a);\n", [3]),
            "nrows_ncols_suffix_word": (
                "    work(prefix, a_nrows,\n"
                "         a_ncols);\n", [3]),
            "nrows_ncols_different_suffix": (
                "    work(prefix, nrows_a,\n"
                "         ncols_b);\n", []),
            "nrows_ncols_different_owners": (
                "    work(prefix, a->nrows,\n"
                "         b->ncols);\n", []),
            "nrows_ncols_not_whole_words": (
                "    work(prefix, xnrows,\n"
                "         xncols);\n", []),
            "nrows_ncols_reversed": (
                "    work(prefix, ncols,\n"
                "         nrows);\n", []),
            "length_shared_first_line": (
                "    work(prefix, items,\n"
                "         LENGTH(items));\n", [3]),
            "length_shared_second_line": (
                "    work(prefix,\n"
                "         items,\n"
                "         LENGTH(items), tail);\n", [4]),
            "length_same_line": (
                "    work(prefix, items, LENGTH(items));\n", []),
            "length_separate_lines": (
                "    work(prefix,\n"
                "         items,\n"
                "         LENGTH(items));\n", [4]),
            "length_two_arguments": (
                "    work(items,\n"
                "         LENGTH(items));\n", [3]),
            "length_member_access": (
                "    work(prefix, holder->items,\n"
                "         LENGTH(holder->items));\n", [3]),
            "length_indexed_array": (
                "    work(prefix, matrix[i],\n"
                "         LENGTH(matrix[i]));\n", [3]),
            "length_parenthesized_operand": (
                "    work(prefix, items,\n"
                "         LENGTH((items)));\n", [3]),
            "length_with_comment": (
                "    work(prefix, items,\n"
                "         LENGTH(/* count */ items));\n", [3]),
            "length_different_array": (
                "    work(prefix, items,\n"
                "         LENGTH(other_items));\n", []),
            "length_has_extra_argument": (
                "    work(prefix, items,\n"
                "         LENGTH(items, extra));\n", []),
            "length_has_extra_operation": (
                "    work(prefix, items,\n"
                "         LENGTH(items) + 1);\n", []),
            "length_nested_in_other_call": (
                "    work(prefix, items,\n"
                "         consume(LENGTH(items)));\n", []),
            "length_nested_array_name_differs": (
                "    work(prefix, holder->items,\n"
                "         LENGTH(other->items));\n", []),
            "length_not_first_argument": (
                "    work(prefix, &items,\n"
                "         LENGTH(items));\n", []),
            "opt_strlen32_shared_first_line": (
                "    work(prefix, string,\n"
                "         opt_strlen32(string));\n", [3]),
            "opt_strlen32_shared_second_line": (
                "    work(prefix,\n"
                "         string,\n"
                "         opt_strlen32(string), tail);\n", [4]),
            "opt_strlen32_same_line": (
                "    work(prefix, string, opt_strlen32(string));\n", []),
            "opt_strlen32_separate_lines": (
                "    work(prefix,\n"
                "         string,\n"
                "         opt_strlen32(string));\n", [4]),
            "opt_strlen32_member_access": (
                "    work(prefix, holder->string,\n"
                "         opt_strlen32(holder->string));\n", [3]),
            "opt_strlen32_other_string": (
                "    work(prefix, string,\n"
                "         opt_strlen32(other));\n", []),
            "opt_strlen32_extra_argument": (
                "    work(prefix, string,\n"
                "         opt_strlen32(string, extra));\n", []),
            "array_macro_requested_example": (
                "    boiler_combustion_equilibrium(mfuel*wf, mfueldry, cwev,\n"
                "                                  cthd*(u[2] + c3_mpa), &x[BOILER_EST_IX_MW],\n"
                "                                  &x[BOILER_EST_IX_MF]);\n", [4]),
            "array_macro_joined": (
                "    work(prefix,\n"
                "         &x[IX_MW], &x[IX_MF]);\n", []),
            "array_macro_fits_on_one_line": (
                "    work(prefix,\n"
                "         &x[IX_MW],\n"
                "         &x[IX_MF]);\n", [4]),
            "array_macro_values": (
                "    work(prefix, x[IX_MW],\n"
                "         x[IX_MF]);\n", [3]),
            "array_macro_member_array": (
                "    work(prefix, s->rows[i].x[IX_MW],\n"
                "         s->rows[i].x[IX_MF]);\n", [3]),
            "array_macro_generated_name": (
                "    work(prefix, u[CY_INPUT_SLOT_boiler_qf],\n"
                "         u[CY_INPUT_SLOT_boiler_qs]);\n", [3]),
            "array_macro_different_arrays": (
                "    work(prefix, x[IX_MW],\n"
                "         y[IX_MF]);\n", []),
            "array_macro_different_owners": (
                "    work(prefix, a->x[IX_MW],\n"
                "         b->x[IX_MF]);\n", []),
            "array_macro_different_rows": (
                "    work(prefix, x[i][IX_MW],\n"
                "         x[j][IX_MF]);\n", []),
            "array_macro_variable_index": (
                "    work(prefix, x[mw_idx],\n"
                "         x[mf_idx]);\n", []),
            "array_macro_literal_index": (
                "    work(prefix, x[0],\n"
                "         x[1]);\n", []),
            "array_macro_one_variable_index": (
                "    work(prefix, x[IX_MW],\n"
                "         x[i]);\n", []),
            "array_macro_extra_operation": (
                "    work(prefix, x[IX_MW],\n"
                "         2*x[IX_MF]);\n", []),
            "array_macro_member_of_element": (
                "    work(prefix, x[IX_MW].a,\n"
                "         x[IX_MF].a);\n", []),
            "array_macro_not_adjacent": (
                "    work(prefix, x[IX_MW], tail,\n"
                "         x[IX_MF]);\n", []),
            "array_macro_run_of_three": (
                "    work(prefix, x[IX_A], x[IX_B],\n"
                "         x[IX_C]);\n", []),
            "array_macro_pairs_of_two_arrays": (
                "    work(x[IX_A], x[IX_B], y[IX_A],\n"
                "         y[IX_B]);\n", [3]),
            "strlen32_shared_first_line": (
                "    work(prefix, string,\n"
                "         strlen32(string));\n", [3]),
            "strlen32_shared_second_line": (
                "    work(prefix,\n"
                "         string,\n"
                "         strlen32(string), tail);\n", [4]),
            "strlen32_same_line": (
                "    work(prefix, string, strlen32(string));\n", []),
            "strlen32_separate_lines": (
                "    work(prefix,\n"
                "         string,\n"
                "         strlen32(string));\n", [4]),
            "strlen32_other_string": (
                "    work(prefix, string,\n"
                "         strlen32(other));\n", []),
            "integer_then_floats": (
                "    work(0, 1.0,\n"
                "         2.0f);\n", [3]),
            "null_then_floats": (
                "    work(NULL,\n"
                "         1e-3,\n"
                "         -2.0);\n", [4]),
            "float_pair_followed_by_integer": (
                "    work(0,\n"
                "         1.0,\n"
                "         2.0, 3);\n", [4]),
            "float_then_integers": (
                "    work(0.0f, 0xdead,\n"
                "         -2UL);\n", [3]),
            "null_then_integers": (
                "    work(NULL,\n"
                "         1,\n"
                "         2);\n", [4]),
            "integer_pair_followed_by_noninteger": (
                "    work(.5,\n"
                "         1,\n"
                "         2, tail);\n", [4]),
            "hexadecimal_floats": (
                "    work(0xFE, 0x1.fp-2,\n"
                "         0X2P1F);\n", [3]),
            "parenthesized_literals": (
                "    work((NULL), (+1.0),\n"
                "         (-2.0));\n", [3]),
            "numeric_pair_joined": (
                "    work(0,\n"
                "         1.0, 2.0);\n", []),
            "numeric_pair_too_wide": (
                "    work_with_a_very_long_function_name_for_a_boundary(NULL,\n"
                "                                                       1234567890123.0,\n"
                "                                                       1234567890123.0);\n", []),
            "three_floats": (
                "    work(0, 1.0,\n"
                "         2.0, 3.0);\n", []),
            "three_integers": (
                "    work(NULL, 1,\n"
                "         2, 3);\n", []),
            "float_pair_without_predecessor": (
                "    work(1.0,\n"
                "         2.0);\n", []),
            "nonliteral_predecessor": (
                "    work(prefix, 1.0,\n"
                "         2.0);\n", []),
            "numeric_expression_not_literal": (
                "    work(NULL, 1.0 + x,\n"
                "         2.0);\n", []),
            "mixed_numeric_kinds": (
                "    work(NULL, 1,\n"
                "         2.0);\n", []),
            "unrelated_names": (
                "    work(prefix, properties,\n"
                "         notproperties, tail);\n", []),
            "unrelated_address_of_names": (
                "    work(prefix, &properties,\n"
                "         &nother, tail);\n", []),
            "array_element_is_not_plain_variable": (
                "    work(prefix, &properties[0],\n"
                "         &nproperties, tail);\n", []),
        }

        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp) / "src" / "related_args.c"
            path.parent.mkdir()
            for name, (body, expected_lines) in cases.items():
                with self.subTest(case=name):
                    path.write_text("void f(void) {\n" + body + "}\n",
                                    encoding="utf-8")
                    result = subprocess.run(
                        [str(CSANE), "--no-project-config", "--file", str(path)],
                        cwd=tmp, text=True, capture_output=True,
                        check=False,
                    )
                    self.assertIn(result.returncode, (0, 1), result.stderr)
                    found = [int(line) for line in re.findall(
                        r":(\d+):\d+: error\[FMT-RELATED-ARGS\]",
                        result.stdout,
                    )]
                    self.assertEqual(found, expected_lines,
                                     result.stdout + result.stderr)

            signatures = {
                "declaration_len_pair": (
                    "void work(int32 prefix, char *string,\n"
                    "          int32 string_len);\n", [2]),
                "header_len_pair": (
                    "void work(int32 prefix, char *string,\n"
                    "          int32 string_len) {}\n", [2]),
                "declaration_n_pair": (
                    "void work(int32 prefix, char *items,\n"
                    "          int32 nitems);\n", [2]),
                "header_xy_pair": (
                    "void work(int32 prefix, int32 axis_x,\n"
                    "          int32 axis_y) {}\n", [2]),
                "declaration_start_stop_pair": (
                    "void work(int32 prefix, int32 start,\n"
                    "          int32 stop);\n", [2]),
                "declaration_start_end_pair": (
                    "void work(int32 prefix, int32 start,\n"
                    "          int32 end);\n", [2]),
                "declaration_separate_lines": (
                    "void work(int32 prefix,\n"
                    "          char *string,\n"
                    "          int32 string_len);\n", [3]),
                "header_pair_before_other_parameter": (
                    "CY_PUBLIC int32\n"
                    "cy_fit_stage_set_initial_state_active_wlen(CyFitProblem *fit,\n"
                    "                                           int32 stage_idx,\n"
                    "                                           char *name,\n"
                    "                                           int32 name_len,\n"
                    "                                           bool active) {\n"
                    "    return 0;\n"
                    "}\n", [5]),
                "header_pair_joined": (
                    "CY_PUBLIC int32\n"
                    "cy_fit_stage_set_initial_state_active_wlen(CyFitProblem *fit,\n"
                    "                                           int32 stage_idx,\n"
                    "                                           char *name, int32 name_len,\n"
                    "                                           bool active) {\n"
                    "    return 0;\n"
                    "}\n", []),
                "header_same_line": (
                    "void work(int32 prefix, char *string, "
                    "int32 string_len) {}\n", []),
            }
            for name, (source, expected_lines) in signatures.items():
                with self.subTest(case=name):
                    path.write_text(source, encoding="utf-8")
                    result = subprocess.run(
                        [str(CSANE), "--no-project-config", "--file", str(path)],
                        cwd=tmp, text=True, capture_output=True,
                        check=False,
                    )
                    self.assertIn(result.returncode, (0, 1), result.stderr)
                    found = [int(line) for line in re.findall(
                        r":(\d+):\d+: error\[FMT-RELATED-ARGS\]",
                        result.stdout,
                    )]
                    self.assertEqual(found, expected_lines,
                                     result.stdout + result.stderr)


if __name__ == "__main__":
    unittest.main()
