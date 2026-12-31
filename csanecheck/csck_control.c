// SPDX-License-Identifier: AGPL
// Copyright (c) 2026 Lucas Mior

#if !defined(CSANECHECK_CONTROL_C)
#define CSANECHECK_CONTROL_C

#include "cbase.h"
#include "csck.h"

static int32
csane_control_first(CsaneFile *file, CsaneStatement *stmt) {
    int32 index = token_range_first_significant(file->tokens, stmt->tokens);
    return index < stmt->tokens.end ? index : -1;
}

static void
csane_control_issue(CsaneFile *file, CsaneStatement *stmt,
                    char *rule, int32 rule_len, char *message) {
    int32 token = csane_control_first(file, stmt);
    if (token >= 0) {
        csane_rule_issue(file, file->tokens->tokens[token].offset,
                         rule, rule_len, message);
    }
}

static bool
csane_control_block(CsaneFile *file, int32 index) {
    CsaneStatement *stmt;
    int32 first;

    if (index < 0 || index >= ARRAY_LEN(file->statements->items)) {
        return false;
    }

    stmt = &file->statements->items[index];
    if (stmt->kind == CSANE_STMT_BLOCK) {
        return true;
    }

    /* An unmatched closing brace can make a block OPAQUE, but its opening
     * token still establishes that curly braces were present. */
    first = csane_control_first(file, stmt);
    return stmt->kind == CSANE_STMT_OPAQUE && first >= 0
           && TOKEN_IS(&file->tokens->tokens[first], "{");
}

/* Compare the complete brace spans, using the enclosing function body
 * instead of its signature so multiline parameter lists do not distort
 * the ratio. Strictly more than four fifths is too large. */
static bool
csane_control_large_artificial_block(CsaneFile *file, CsaneStatement *stmt) {
    CsaneTopItem function;
    int32 opening;
    int32 closing;
    int64 block_size;
    int64 body_size;

    if (stmt->function < 0
        || stmt->function >= ARRAY_LEN(file->toplevel->items)) {
        return false;
    }

    function = file->toplevel->items[stmt->function];
    if (function.kind != CSANE_TOP_FUNCTION_DEFINITION
        || function.body.first < 0
        || function.body.end <= function.body.first
        || function.body.end > ARRAY_LEN(file->tokens->tokens)) {
        return false;
    }

    opening = function.body.first;
    closing = function.body.end - 1;
    if (!TOKEN_IS(&file->tokens->tokens[opening], "{")
        || !TOKEN_IS(&file->tokens->tokens[closing], "}")) {
        return false;
    }

    block_size = stmt->source.end - stmt->source.start;
    body_size = file->tokens->tokens[closing].offset
                + file->tokens->tokens[closing].len
                - file->tokens->tokens[opening].offset;
    if (body_size <= 0 || block_size <= 0
        || stmt->source.start <= file->tokens->tokens[opening].offset
        || stmt->source.end > file->tokens->tokens[closing].offset) {
        return false;
    }
    return block_size*5 > body_size*4;
}

static bool
csane_control_for_empty(CsaneFile *file, int32 index) {
    CsaneStatement *body;
    int32 first;

    if (index < 0 || index >= ARRAY_LEN(file->statements->items)) {
        return false;
    }

    body = &file->statements->items[index];
    first = csane_control_first(file, body);
    return body->kind == CSANE_STMT_SIMPLE && first >= 0
           && TOKEN_IS(&file->tokens->tokens[first], ";");
}

/* Case labels in #if branches are parsed in a separate source stream.
 * Locate the nearest containing switch by original source span when no
 * statement-parent relationship is available. */

/* A control header can appear in either branch just before #endif,
 * followed by a shared block. Consult that last branch token only for the
 * formatting exception; do not merge branch statement streams. */

/* For a block detached from its surrounding statements by a directive,
 * recover only the preceding header/initializer clue. No macro expansion or
 * translation-unit type information is required. */

/* Only a comparison at the outermost expression level qualifies. Nested
 * comparisons, compound boolean conditions, and ternaries remain outside
 * this deliberately narrow formatting rule. */
static bool
csane_control_comparator(Token *token) {
    return TOKEN_IS(token, "==") || TOKEN_IS(token, "!=")
           || TOKEN_IS(token, "<") || TOKEN_IS(token, "<=")
           || TOKEN_IS(token, ">") || TOKEN_IS(token, ">=");
}

/* A single predicate or assignment can also be joined. Preserve compound
 * boolean conditions and ternaries even when their flattened form fits: those
 * breaks may communicate the logical structure of the expression. */

/* The source line may begin with indentation or with the closing brace and
 * else preceding an else-if. Do not join an unrelated statement or comment. */

/* Require the closing brace on the same physical line as the header, and
 * no trailing comment or other statement after it. */

static bool
csane_control_call_args_fit(Tokenization *tokens,
                            int32 call_open, int32 call_close,
                            int32 tail_end, int32 first_prefix_width,
                            int32 column_limit) {
    CsaneTokenView args;
    int32 first_arg;

    if (first_prefix_width < 0 || first_prefix_width >= column_limit
        || !csane_tokens_view(&args, tokens,
                              (TokenRange){call_open + 1, call_close})) {
        return false;
    }

    first_arg = csane_tokens_next(&args, call_open);
    if (first_arg >= call_close) {
        int32 tail_width =
            csane_wrap_flat_length(tokens->text,
                                   tokens->tokens[call_close].offset,
                                   tail_end, column_limit);

        return (tail_width >= 0)
               && (first_prefix_width + tail_width <= column_limit);
    }

    for (int32 arg = first_arg; arg < call_close;) {
        int32 comma = csane_tokens_top_level(&args, arg - 1, SL(","));
        int32 start = tokens->tokens[arg].offset;
        int32 end;
        int32 width;

        if (comma < 0) {
            return false;
        }

        if (comma < call_close) {
            end = tokens->tokens[comma].offset + 1;
        } else {
            end = tail_end;
        }
        width = csane_wrap_flat_length(tokens->text, start, end, column_limit);
        if (width < 0 || (first_prefix_width + width > column_limit)) {
            return false;
        }

        if (comma == call_close) {
            break;
        }
        arg = csane_tokens_next(&args, comma);
        if (arg >= call_close) {
            return false;
        }
    }
    return true;
}

/* Within an if condition, prefer starting a call on the assignment line
 * and wrapping its arguments. Only require this when the first argument and
 * every aligned continuation fit the configured column limit. */
static void
csane_control_if_assignment_wrap(CsaneFile *file, CsaneStatement *stmt) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view;
    CsaneTokenView args;
    int32 first;
    int32 last;
    int32 open;
    int32 close;
    int32 assignment = -1;
    int32 name;
    int32 call_open;
    int32 call_close;
    int32 first_arg;
    int32 arg_column;
    int32 line_start;
    int32 close_end;
    int32 width;

    if (stmt->kind != CSANE_STMT_IF || file->column_limit <= 0
        || !csane_tokens_view(&view, tokens, stmt->header)) {
        return;
    }

    first = token_range_first_significant(tokens, stmt->header);
    last = token_range_last_significant(tokens, stmt->header);
    if (first < 0 || last <= first) {
        return;
    }

    open = csane_tokens_next(&view, first);
    if (open >= last || !TOKEN_IS(&tokens->tokens[open], "(")) {
        return;
    }

    close = csane_tokens_match(&view, open);
    if (close != last || !csane_wrap_safe(file, first, close, true)) {
        return;
    }

    for (int32 i = open + 1; i < close; i += 1) {
        if (!TOKEN_IS(&tokens->tokens[i], "=")) {
            continue;
        }
        if (assignment >= 0) {
            return;
        }

        assignment = i;
    }
    if (assignment < 0) {
        return;
    }

    name = csane_tokens_next(&view, assignment);
    if (name >= close || tokens->tokens[name].kind != TOKEN_IDENT
        || tokenization_token_location(tokens, assignment).line
           == tokenization_token_location(tokens, name).line) {
        return;
    }

    call_open = csane_tokens_next(&view, name);
    if (call_open >= close || !TOKEN_IS(&tokens->tokens[call_open], "(")) {
        return;
    }

    call_close = csane_tokens_match(&view, call_open);
    if (call_close < 0 || call_close >= close
        || !csane_tokens_view(&args, tokens,
                              (TokenRange){call_open + 1, call_close})) {
        return;
    }

    first_arg = csane_tokens_next(&args, call_open);
    if (first_arg >= call_close) {
        return;
    }

    line_start = tokens->tokens[first].offset;
    while (line_start > 0 && tokens->text[line_start - 1] != '\n') {
        line_start -= 1;
    }
    /* A header that fits entirely is already handled by FMT-IF-WRAP. */
    close_end = tokens->tokens[close].offset + tokens->tokens[close].len;
    {
        SourceLocation location = tokenization_token_location(tokens, close);
        int32 line_end = tokenization_physical_line_end_offset(tokens,
                                                               location.line);
        int32 full_width;
        int32 tail = close_end;

        while (line_end > line_start
               && (tokens->text[line_end - 1] == '\n'
                   || tokens->text[line_end - 1] == '\r')) {
            line_end -= 1;
        }
        full_width = csane_wrap_flat_length(tokens->text,
                                            line_start, line_end,
                                            file->column_limit);

        if (BETWEEN(full_width, 0, file->column_limit)) {
            return;
        }

        while (tail < line_end && tokens->text[tail] == ' ') {
            tail += 1;
        }
        if (tail < line_end && tokens->text[tail] == '{') {
            close_end = tail + 1;
        }
    }
    arg_column = csane_wrap_flat_length(tokens->text, line_start,
                                        tokens->tokens[first_arg].offset,
                                        file->column_limit);
    if (arg_column < 0 || arg_column >= file->column_limit) {
        return;
    }

    for (int32 arg = first_arg; arg < call_close;) {
        int32 comma = csane_tokens_top_level(&args, arg - 1, SL(","));
        int32 end;
        int32 start = arg == first_arg ? line_start
                                       : tokens->tokens[arg].offset;

        if (comma < 0) {
            return;
        }

        if (comma < call_close) {
            end = tokens->tokens[comma].offset + 1;
        } else {
            end = close_end;
        }
        width = csane_wrap_flat_length(tokens->text, start, end,
                                       file->column_limit);
        if (width < 0 || (arg != first_arg && width + arg_column
                                             > file->column_limit)
            || (arg == first_arg && width > file->column_limit)) {
            return;
        }

        if (comma == call_close) {
            break;
        }
        arg = csane_tokens_next(&args, comma);
        if (arg >= call_close) {
            return;
        }
    }
    csane_rule_issue(file, tokens->tokens[assignment].offset,
                     SL("FMT-IF-ASSIGN-WRAP"),
                     "wrap call arguments before breaking after = in if");
}

/* If only the final comparison was wrapped, keep the preceding call's
 * argument breaks and join the short comparison to its last argument line.
 * The whole-header rule handles cases where everything fits on one line. */
static void
csane_control_if_comparator_wrap(CsaneFile *file, CsaneStatement *stmt) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view;
    CsaneTokenView condition_view;
    TokenRange condition;
    int32 first;
    int32 last;
    int32 open;
    int32 close;
    int32 comparison = -1;
    int32 previous;
    int32 comparison_line;
    int32 comparison_start;
    int32 previous_start;
    int32 end;
    int32 tail;
    int32 width;

    if (stmt->kind != CSANE_STMT_IF || file->column_limit <= 0
        || !csane_tokens_view(&view, tokens, stmt->header)) {
        return;
    }

    first = token_range_first_significant(tokens, stmt->header);
    last = token_range_last_significant(tokens, stmt->header);
    if (first < 0 || last <= first) {
        return;
    }

    open = csane_tokens_next(&view, first);
    if (open >= last || !TOKEN_IS(&tokens->tokens[open], "(")) {
        return;
    }

    close = csane_tokens_match(&view, open);
    if (close != last || !csane_wrap_safe(file, first, close, true)) {
        return;
    }

    condition = csane_tokens_unwrap(&view, (TokenRange){open + 1, close});
    if (!csane_tokens_view(&condition_view, tokens, condition)) {
        return;
    }

    for (int32 i = condition.first; i < condition.end; i += 1) {
        Token *token = &tokens->tokens[i];

        if (TOKEN_IS(token, "&&") || TOKEN_IS(token, "||")
            || TOKEN_IS(token, "?") || TOKEN_IS(token, ":")) {
            return;
        }

        if (csane_control_comparator(token)) {
            if (comparison >= 0) {
                return;
            }

            comparison = i;
        }
    }
    if (comparison < 0) {
        return;
    }

    /* The comparison must be at the outer condition level, not inside a
     * call, subscript or parenthesized operand. */
    for (int32 i = csane_tokens_next(&condition_view, condition.first - 1);
         i < condition.end; i = csane_tokens_next(&condition_view, i)) {
        if (i == comparison) {
            break;
        }
        if (token_is_open_delimiter(&tokens->tokens[i])) {
            i = csane_tokens_match(&condition_view, i);
            if (i < 0) {
                return;
            }
        }
        if (i >= comparison) {
            return;
        }
    }
    previous = csane_tokens_previous(&condition_view, comparison);
    comparison_line = tokenization_token_location(tokens, comparison).line;
    if (previous < condition.first
        || tokenization_token_location(tokens, previous).line
           != comparison_line - 1
        || tokenization_token_location(tokens, close).line
           != comparison_line) {
        return;
    }

    comparison_start = tokens->tokens[comparison].offset;
    while (comparison_start > 0
           && tokens->text[comparison_start - 1] != '\n') {
        comparison_start -= 1;
    }
    for (int32 i = comparison_start;
         i < tokens->tokens[comparison].offset; i += 1) {
        if (tokens->text[i] != ' ' && tokens->text[i] != '\t') {
            return;
        }
    }
    for (int32 i = tokens->tokens[previous].offset
                     + tokens->tokens[previous].len;
         i < comparison_start; i += 1) {
        if (tokens->text[i] != ' ' && tokens->text[i] != '\t'
            && tokens->text[i] != '\r' && tokens->text[i] != '\n') {
            return;
        }
    }
    end = tokenization_physical_line_end_offset(tokens, comparison_line);
    while (end > comparison_start
           && (tokens->text[end - 1] == '\n'
               || tokens->text[end - 1] == '\r')) {
        end -= 1;
    }
    tail = tokens->tokens[close].offset + tokens->tokens[close].len;
    while (tail < end && tokens->text[tail] == ' ') {
        tail += 1;
    }
    if (tail >= end || tokens->text[tail] != '{') {
        return;
    }

    tail += 1;
    while (tail < end && tokens->text[tail] == ' ') {
        tail += 1;
    }
    if (tail != end) {
        return;
    }

    /* Report only when the entire header cannot already be flattened. */
    previous_start = tokens->tokens[first].offset;
    while (previous_start > 0
           && tokens->text[previous_start - 1] != '\n') {
        previous_start -= 1;
    }
    width = csane_wrap_flat_length(tokens->text, previous_start, end,
                                   file->column_limit);
    if (BETWEEN(width, 0, file->column_limit)) {
        return;
    }

    previous_start = comparison_start - 1;
    while (previous_start > 0
           && tokens->text[previous_start - 1] != '\n') {
        previous_start -= 1;
    }
    width = csane_wrap_flat_length(tokens->text, previous_start, end,
                                   file->column_limit);
    if (BETWEEN(width, 0, file->column_limit)) {
        csane_rule_issue(file, tokens->tokens[comparison].offset,
                         SL("FMT-IF-COMPARATOR-WRAP"),
                         "final comparison fits on the preceding if line");
        return;
    }

    {
        CsaneTokenView lhs_view;
        TokenRange lhs;
        int32 assignment = -1;
        int32 callee_start;
        int32 cursor;
        int32 call_open;
        int32 call_close;
        int32 line_start;
        int32 if_col;
        int32 callee_len;
        int32 assign_line_width;
        int32 call_indent;
        bool assignment_broken;

        if (!csane_tokens_view(&lhs_view, tokens,
                               (TokenRange){condition.first, comparison})) {
            return;
        }

        lhs = csane_tokens_unwrap(&lhs_view,
                                  (TokenRange){condition.first, comparison});
        if (!csane_tokens_view(&lhs_view, tokens, lhs)) {
            return;
        }

        for (int32 i = csane_tokens_next(&lhs_view, lhs.first - 1);
             i < lhs.end; i = csane_tokens_next(&lhs_view, i)) {
            if (token_is_open_delimiter(&tokens->tokens[i])) {
                i = csane_tokens_match(&lhs_view, i);
                if (i < 0) {
                    return;
                }
                continue;
            }
            if (TOKEN_IS(&tokens->tokens[i], "=")) {
                if (assignment >= 0) {
                    return;
                }
                assignment = i;
            }
        }
        if (assignment < 0) {
            return;
        }

        callee_start = csane_tokens_next(&lhs_view, assignment);
        if (callee_start >= lhs.end
            || tokens->tokens[callee_start].kind != TOKEN_IDENT) {
            return;
        }

        cursor = callee_start;
        for (;;) {
            int32 next = csane_tokens_next(&lhs_view, cursor);

            if (next >= lhs.end) {
                return;
            }

            if (TOKEN_IS(&tokens->tokens[next], "(")) {
                call_open = next;
                break;
            }
            if (!TOKEN_IS(&tokens->tokens[next], ".")
                && !TOKEN_IS(&tokens->tokens[next], "->")) {
                return;
            }

            cursor = csane_tokens_next(&lhs_view, next);
            if (cursor >= lhs.end
                || tokens->tokens[cursor].kind != TOKEN_IDENT) {
                return;
            }
        }
        call_close = csane_tokens_match(&lhs_view, call_open);
        if (call_close < 0 || call_close >= lhs.end
            || csane_tokens_next(&lhs_view, call_close) != lhs.end) {
            return;
        }

        line_start = tokens->tokens[first].offset;
        while (line_start > 0 && tokens->text[line_start - 1] != '\n') {
            line_start -= 1;
        }
        if_col = csane_wrap_flat_length(tokens->text, line_start,
                                        tokens->tokens[first].offset,
                                        file->column_limit);
        {
            int32 call_open_end = tokens->tokens[call_open].offset + 1;

            callee_len =
                csane_wrap_flat_length(tokens->text,
                                       tokens->tokens[callee_start].offset,
                                       call_open_end, file->column_limit);
        }
        if (if_col < 0 || callee_len < 0) {
            return;
        }

        assignment_broken =
            tokenization_token_location(tokens, assignment).line
            != tokenization_token_location(tokens, callee_start).line;
        if (!assignment_broken) {
            int32 same_line_prefix =
                csane_wrap_flat_length(tokens->text, line_start,
                                       tokens->tokens[call_open].offset + 1,
                                       file->column_limit);

            if (csane_control_call_args_fit(tokens, call_open, call_close, end,
                                            same_line_prefix,
                                            file->column_limit)) {
                csane_rule_issue(file, tokens->tokens[comparison].offset,
                                 SL("FMT-IF-ASSIGN-COMPARATOR-WRAP"),
                                 "wrap call arguments or break after = before "
                                 "breaking before comparison in if");
                return;
            }
        }

        assign_line_width =
            csane_wrap_flat_length(tokens->text, line_start,
                                   tokens->tokens[assignment].offset + 1,
                                   file->column_limit);
        if (!BETWEEN(assign_line_width, 0, file->column_limit)) {
            return;
        }

        call_indent = if_col + 8;
        if (assignment_broken) {
            int32 callee_line_start = tokens->tokens[callee_start].offset;
            int32 actual_indent;

            while (callee_line_start > 0
                   && tokens->text[callee_line_start - 1] != '\n') {
                callee_line_start -= 1;
            }
            actual_indent =
                csane_wrap_flat_length(tokens->text, callee_line_start,
                                       tokens->tokens[callee_start].offset,
                                       file->column_limit);
            if (actual_indent >= 0 && actual_indent < call_indent) {
                call_indent = actual_indent;
            }
        }
        if (csane_control_call_args_fit(tokens, call_open, call_close, end,
                                        call_indent + callee_len,
                                        file->column_limit)) {
            csane_rule_issue(file, tokens->tokens[comparison].offset,
                             SL("FMT-IF-ASSIGN-COMPARATOR-WRAP"),
                             "wrap call arguments or break after = before "
                             "breaking before comparison in if");
        }
    }
}

static bool
csane_control_len_zero_operand(CsaneTokenView *view, int32 op, bool before,
                               bool want_len) {
    Tokenization *tokens = view->tokens;
    CsaneTokenView local;
    TokenRange range;
    int32 edge;
    int32 other;
    int32 i;
    int32 last;

    if (before) {
        edge = csane_tokens_previous(view, op);
        if (edge < view->range.first) {
            return false;
        }

        range.end = edge + 1;
        range.first = edge;
        if (TOKEN_IS(&tokens->tokens[edge], ")")) {
            int32 name;

            range.first = csane_tokens_match(view, edge);
            if (range.first < view->range.first) {
                return false;
            }

            name = csane_tokens_previous(view, range.first);
            if (name >= view->range.first
                && tokens->tokens[name].kind == TOKEN_IDENT) {
                range.first = name;
            }
        }
        if (tokens->tokens[range.first].kind == TOKEN_IDENT) {
            for (;;) {
                int32 separator = csane_tokens_previous(view, range.first);
                int32 owner = csane_tokens_previous(view, separator);

                if (separator < view->range.first || owner < view->range.first
                    || (!TOKEN_IS(&tokens->tokens[separator], ".")
                        && !TOKEN_IS(&tokens->tokens[separator], "->"))
                    || tokens->tokens[owner].kind != TOKEN_IDENT) {
                    break;
                }
                range.first = owner;
            }
        }
        other = csane_tokens_previous(view, range.first);
        if (other >= view->range.first) {
            Token *token = &tokens->tokens[other];

            if (!TOKEN_IS(token, "(") && !TOKEN_IS(token, "[")
                && !TOKEN_IS(token, "{") && !TOKEN_IS(token, ",")
                && !TOKEN_IS(token, ";") && !TOKEN_IS(token, "=")
                && !TOKEN_IS(token, "&&") && !TOKEN_IS(token, "||")
                && !TOKEN_IS(token, "?") && !TOKEN_IS(token, ":")
                && !TOKEN_IS(token, "!")) {
                return false;
            }
        }
    } else {
        edge = csane_tokens_next(view, op);
        if (edge >= view->range.end) {
            return false;
        }

        range.first = edge;
        if (TOKEN_IS(&tokens->tokens[edge], "(")) {
            int32 close = csane_tokens_match(view, edge);

            if (close < 0) {
                return false;
            }

            range.end = close + 1;
        } else {
            range.end = edge + 1;
            if (tokens->tokens[edge].kind == TOKEN_IDENT) {
                int32 call;

                for (;;) {
                    int32 separator = csane_tokens_next(view, range.end - 1);
                    int32 member = csane_tokens_next(view, separator);

                    if (separator >= view->range.end
                        || member >= view->range.end
                        || (!TOKEN_IS(&tokens->tokens[separator], ".")
                            && !TOKEN_IS(&tokens->tokens[separator], "->"))
                        || tokens->tokens[member].kind != TOKEN_IDENT) {
                        break;
                    }
                    range.end = member + 1;
                }
                call = csane_tokens_next(view, range.end - 1);
                if (call < view->range.end
                    && TOKEN_IS(&tokens->tokens[call], "(")) {
                    int32 close = csane_tokens_match(view, call);

                    if (close < 0) {
                        return false;
                    }

                    range.end = close + 1;
                }
            }
        }
        other = csane_tokens_next(view, range.end - 1);
        if (other < view->range.end) {
            Token *token = &tokens->tokens[other];

            if (!TOKEN_IS(token, ")") && !TOKEN_IS(token, "]")
                && !TOKEN_IS(token, "}") && !TOKEN_IS(token, ",")
                && !TOKEN_IS(token, ";") && !TOKEN_IS(token, "&&")
                && !TOKEN_IS(token, "||") && !TOKEN_IS(token, "?")
                && !TOKEN_IS(token, ":") && !TOKEN_IS(token, "==")
                && !TOKEN_IS(token, "!=")) {
                return false;
            }
        }
    }

    range = csane_tokens_unwrap(view, range);
    if (!csane_tokens_subview(&local, view, range)) {
        return false;
    }

    i = csane_tokens_next(&local, range.first - 1);
    if (i >= range.end) {
        return false;
    }

    if (!want_len) {
        return TOKEN_IS(&tokens->tokens[i], "0")
               && tokens->tokens[i].kind == TOKEN_LITERAL
               && csane_tokens_next(&local, i) >= range.end;
    }
    if (tokens->tokens[i].kind != TOKEN_IDENT) {
        return false;
    }

    last = i;
    i = csane_tokens_next(&local, i);
    while (i < range.end
           && (TOKEN_IS(&tokens->tokens[i], ".")
               || TOKEN_IS(&tokens->tokens[i], "->"))) {
        i = csane_tokens_next(&local, i);
        if (i >= range.end || tokens->tokens[i].kind != TOKEN_IDENT) {
            return false;
        }

        last = i;
        i = csane_tokens_next(&local, i);
    }
    if (i < range.end && TOKEN_IS(&tokens->tokens[i], "(")) {
        int32 close = csane_tokens_match(&local, i);

        if (close < 0) {
            return false;
        }

        i = csane_tokens_next(&local, close);
    }
    if (i < range.end) {
        return false;
    }

    {
        Token *name = &tokens->tokens[last];

        return name->len > 4 && ENDS_WITH(name->text, name->len, "_len");
    }
}

/* Prohibit if (<something>_len == 0); require <= 0 to also guard negatives. */
static void
csane_control_if_len_zero(CsaneFile *file, CsaneStatement *stmt) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view;
    CsaneTokenView cond_view;
    int32 first;
    int32 last;
    int32 open;
    int32 close;

    if (stmt->kind != CSANE_STMT_IF
        || !csane_tokens_view(&view, tokens, stmt->header)) {
        return;
    }

    first = token_range_first_significant(tokens, stmt->header);
    last = token_range_last_significant(tokens, stmt->header);
    if (first < 0 || last <= first) {
        return;
    }

    open = csane_tokens_next(&view, first);
    if (open >= last || !TOKEN_IS(&tokens->tokens[open], "(")) {
        return;
    }

    close = csane_tokens_match(&view, open);
    if (close != last
        || !csane_tokens_view(&cond_view, tokens,
                              (TokenRange){open + 1, close})) {
        return;
    }

    for (int32 i = csane_tokens_next(&cond_view, open); i < close;
         i = csane_tokens_next(&cond_view, i)) {
        Token *token = &tokens->tokens[i];

        if (TOKEN_IS(token, "[")) {
            int32 matching = csane_tokens_match(&cond_view, i);

            if (matching < 0) {
                return;
            }

            i = matching;
            continue;
        }
        if (TOKEN_IS(token, "(")) {
            int32 prev = csane_tokens_previous(&cond_view, i);

            if (prev > open && tokens->tokens[prev].kind == TOKEN_IDENT) {
                int32 matching = csane_tokens_match(&cond_view, i);

                if (matching < 0) {
                    return;
                }

                i = matching;
            }
            continue;
        }
        if (!TOKEN_IS(token, "==")) {
            continue;
        }
        if (file->preprocessor->token_roles != NULL
            && file->preprocessor->token_roles[i] != C_PP_TOKEN_CODE
            && file->preprocessor->token_roles[i]
               != C_PP_TOKEN_MACRO_REPLACEMENT) {
            continue;
        }
        if ((csane_control_len_zero_operand(&cond_view, i, true, true)
             && csane_control_len_zero_operand(&cond_view, i, false, false))
            || (csane_control_len_zero_operand(&cond_view, i, true, false)
                && csane_control_len_zero_operand(&cond_view, i, false,
                                                  true))) {
            csane_rule_issue(file, token->offset,
                             SL("STYLE-IF-LEN-ZERO"),
                             "use <= 0 instead of == 0 for _len checks in if");
        }
    }
}

/* A flag assigned immediately before breaking out of a one-shot loop,
 * then tested solely to return, can be handled by returning at the point
 * of the assignment instead. Require a parsed sibling guard and a break
 * that actually exits this do-loop, not an inner loop or switch. */
static bool
csane_control_flag_return_loop(CsaneFile *file, int32 loop_idx) {
    CsaneStatements *statements = file->statements;
    CsaneStatement *loop = &statements->items[loop_idx];
    CsaneTopItem *function = &file->toplevel->items[loop->function];
    CsaneTokenView view;
    CsaneStatement *guard = NULL;
    CsaneStatement *block = NULL;
    CsaneStatement *returned = NULL;
    Token *name = NULL;
    int32 next;
    int32 opening;
    int32 closing;
    int32 condition;
    int32 first;
    int32 last;

    if (loop->body < 0
        || !csane_tokens_view(&view, file->tokens, function->body)) {
        return false;
    }

    next = csane_tokens_next(&view, loop->tokens.end - 1);
    for (int32 i = 0; i < ARRAY_LEN(statements->items); i += 1) {
        CsaneStatement *candidate = &statements->items[i];
        if (candidate->kind == CSANE_STMT_IF
            && candidate->tokens.first == next
            && candidate->function == loop->function
            && candidate->owner_region == loop->owner_region
            && candidate->parent == loop->parent) {
            guard = candidate;
            break;
        }
    }
    if (guard == NULL || guard->alternative >= 0 || guard->body < 0
        || !csane_tokens_view(&view, file->tokens, guard->header)) {
        return false;
    }

    opening = csane_tokens_next(&view, guard->header.first);
    closing = csane_tokens_match(&view, opening);
    condition = csane_tokens_next(&view, opening);
    if (!TOKEN_IS(&file->tokens->tokens[opening], "(")
        || closing < 0 || closing != csane_tokens_previous(&view,
                                                           view.range.end)) {
        return false;
    }

    if (TOKEN_IS(&file->tokens->tokens[condition], "!")) {
        condition = csane_tokens_next(&view, condition);
    }
    if (condition >= closing
        || file->tokens->tokens[condition].kind != TOKEN_IDENT
        || csane_tokens_next(&view, condition) != closing) {
        return false;
    }

    name = &file->tokens->tokens[condition];
    block = &statements->items[guard->body];
    if (block->kind != CSANE_STMT_BLOCK || block->first_child < 0
        || block->first_child != block->last_child) {
        return false;
    }

    returned = &statements->items[block->first_child];
    if (returned->kind != CSANE_STMT_SIMPLE
        || !csane_tokens_view(&view, file->tokens, returned->tokens)) {
        return false;
    }

    first = csane_tokens_next(&view, view.range.first - 1);
    last = csane_tokens_previous(&view, view.range.end);
    if (!TOKEN_IS(&file->tokens->tokens[first], "return")
        || !TOKEN_IS(&file->tokens->tokens[last], ";")) {
        return false;
    }

    /* Reject side-effecting return expressions: they are real work after
     * the loop. Accept 'return;', 'return result;' and 'return 0;'. */
    next = csane_tokens_next(&view, first);
    if (next != last) {
        if (TOKEN_IS(&file->tokens->tokens[next], "-")
            || TOKEN_IS(&file->tokens->tokens[next], "+")) {
            next = csane_tokens_next(&view, next);
        }
        if (csane_tokens_next(&view, next) != last) {
            return false;
        }
    }
    for (int32 i = 0; i < ARRAY_LEN(statements->items); i += 1) {
        CsaneStatement *item = &statements->items[i];
        CsaneStatement *branch = NULL;
        CsaneStatement *previous = NULL;
        CsaneTokenView assignment;
        int32 parent;
        int32 a;
        int32 b;

        if (item->kind != CSANE_STMT_SIMPLE || item->parent < 0
            || item->function != loop->function
            || item->owner_region != loop->owner_region
            || !csane_tokens_view(&view, file->tokens, item->tokens)) {
            continue;
        }
        first = csane_tokens_next(&view, view.range.first - 1);
        next = csane_tokens_next(&view, first);
        if (!TOKEN_IS(&file->tokens->tokens[first], "break")
            || !TOKEN_IS(&file->tokens->tokens[next], ";")
            || csane_tokens_next(&view, next) != view.range.end) {
            continue;
        }
        parent = item->parent;
        branch = &statements->items[parent];
        if (branch->kind != CSANE_STMT_BLOCK || branch->parent < 0
            || statements->items[branch->parent].kind != CSANE_STMT_IF
            || statements->items[branch->parent].body != parent) {
            continue;
        }
        /* The most recent breakable ancestor must be this do-loop. */
        for (int32 ancestor = parent; ancestor >= 0;
             ancestor = statements->items[ancestor].parent) {
            CsaneStatement *container = &statements->items[ancestor];
            if (ancestor == loop_idx) {
                break;
            }
            if (container->kind == CSANE_STMT_DO
                || container->kind == CSANE_STMT_FOR
                || container->kind == CSANE_STMT_WHILE
                || container->kind == CSANE_STMT_SWITCH) {
                parent = -1;
                break;
            }
            if (container->parent < 0) {
                parent = -1;
            }
        }
        if (parent < 0) {
            continue;
        }
        for (int32 child = branch->first_child; child >= 0;
             child = statements->items[child].next_sibling) {
            if (child == i) {
                break;
            }
            previous = &statements->items[child];
        }
        if (previous == NULL || previous->next_sibling != i
            || previous->kind != CSANE_STMT_SIMPLE
            || !csane_tokens_view(&assignment, file->tokens,
                                  previous->tokens)) {
            continue;
        }
        a = csane_tokens_next(&assignment, assignment.range.first - 1);
        b = csane_tokens_next(&assignment, a);
        if (file->tokens->tokens[a].kind == TOKEN_IDENT
            && STREQUAL(file->tokens->tokens[a].text,
                        file->tokens->tokens[a].len, name->text, name->len)
            && TOKEN_IS(&file->tokens->tokens[b], "=")) {
            return true;
        }
    }
    return false;
}

/* A fixed member flag followed by return does not use a result from the
 * do-loop. Keep this narrow: calls, cleanup, and computed assignments can
 * perform actual shared work that must remain after a break. */
static bool
csane_control_final_fixed_member_set(CsaneFile *file, CsaneTokenView *view,
                                     int32 *next) {
    Tokenization *tokens = file->tokens;
    int32 cursor = *next;
    bool has_member = false;

    if (cursor >= view->range.end
        || tokens->tokens[cursor].kind != TOKEN_IDENT) {
        return false;
    }

    cursor = csane_tokens_next(view, cursor);
    while (cursor < view->range.end
           && (TOKEN_IS(&tokens->tokens[cursor], "->")
               || TOKEN_IS(&tokens->tokens[cursor], "."))) {
        has_member = true;
        cursor = csane_tokens_next(view, cursor);
        if (cursor >= view->range.end
            || tokens->tokens[cursor].kind != TOKEN_IDENT) {
            return false;
        }

        cursor = csane_tokens_next(view, cursor);
    }
    if (!has_member || cursor >= view->range.end
        || !TOKEN_IS(&tokens->tokens[cursor], "=")) {
        return false;
    }

    cursor = csane_tokens_next(view, cursor);
    if (cursor >= view->range.end
        || (!TOKEN_IS(&tokens->tokens[cursor], "true")
            && !TOKEN_IS(&tokens->tokens[cursor], "false")
            && !TOKEN_IS(&tokens->tokens[cursor], "0")
            && !TOKEN_IS(&tokens->tokens[cursor], "1"))) {
        return false;
    }

    cursor = csane_tokens_next(view, cursor);
    if (cursor >= view->range.end
        || !TOKEN_IS(&tokens->tokens[cursor], ";")) {
        return false;
    }

    *next = csane_tokens_next(view, cursor);
    return true;
}

/* Recognize only the literal one-shot form, not an arbitrary do-loop.
 * Macro definitions are not function statements and are never examined. */
static bool
csane_control_do_while_zero(CsaneFile *file, CsaneStatement *stmt) {
    CsaneTokenView view;
    int32 semicolon;
    int32 close;
    int32 zero;
    int32 open;
    int32 keyword;

    if (stmt->kind != CSANE_STMT_DO
        || !csane_tokens_view(&view, file->tokens, stmt->tokens)) {
        return false;
    }

    semicolon = csane_tokens_previous(&view, view.range.end);
    close = csane_tokens_previous(&view, semicolon);
    zero = csane_tokens_previous(&view, close);
    open = csane_tokens_previous(&view, zero);
    keyword = csane_tokens_previous(&view, open);
    if (keyword < view.range.first) {
        return false;
    }
    return TOKEN_IS(&file->tokens->tokens[semicolon], ";")
           && TOKEN_IS(&file->tokens->tokens[close], ")")
           && TOKEN_IS(&file->tokens->tokens[zero], "0")
           && TOKEN_IS(&file->tokens->tokens[open], "(")
           && TOKEN_IS(&file->tokens->tokens[keyword], "while");
}

/* A break counts only if guarded by an if/else inside this one-shot loop.
 * The nearest breakable ancestor must be the do-loop itself; breaks in a
 * nested loop or switch do not exit the outer loop. */
void
csane_control_conditional_do_check(CsaneFile *file) {
    CsaneStatements *statements = file->statements;
    Tokenization *tokens = file->tokens;

    if (statements == NULL || file->toplevel == NULL || file->is_ryu
        || ENDS_WITH(file->path, file->path_len, ".meta.h")) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(statements->items); i += 1) {
        CsaneStatement *loop = &statements->items[i];
        bool guarded_break = false;

        if (loop->kind != CSANE_STMT_DO || loop->function < 0
            || loop->function >= ARRAY_LEN(file->toplevel->items)
            || !csane_control_do_while_zero(file, loop)) {
            continue;
        }
        if (loop->body >= 0 && csane_control_block(file, loop->body)) {
            for (int32 j = 0; j < ARRAY_LEN(statements->items); j += 1) {
                CsaneStatement *item = &statements->items[j];
                CsaneTokenView view;
                int32 first;
                int32 second;
                bool guarded = false;

                if (item->kind != CSANE_STMT_SIMPLE
                    || item->function != loop->function
                    || item->owner_region != loop->owner_region
                    || !csane_tokens_view(&view, tokens, item->tokens)) {
                    continue;
                }
                first = csane_tokens_next(&view, view.range.first - 1);
                second = csane_tokens_next(&view, first);
                if (first >= view.range.end || second >= view.range.end
                    || !TOKEN_IS(&tokens->tokens[first], "break")
                    || !TOKEN_IS(&tokens->tokens[second], ";")
                    || csane_tokens_next(&view, second) != view.range.end) {
                    continue;
                }
                for (int32 parent = item->parent; parent >= 0;
                     parent = statements->items[parent].parent) {
                    CsaneStatement *ancestor = &statements->items[parent];

                    if (parent == i) {
                        guarded_break = guarded;
                        break;
                    }
                    if (ancestor->kind == CSANE_STMT_DO
                        || ancestor->kind == CSANE_STMT_FOR
                        || ancestor->kind == CSANE_STMT_WHILE
                        || ancestor->kind == CSANE_STMT_SWITCH) {
                        break;
                    }
                    if (ancestor->kind == CSANE_STMT_IF
                        || ancestor->kind == CSANE_STMT_ELSE) {
                        guarded = true;
                    }
                }
                if (guarded_break) {
                    break;
                }
            }
        }
        if (!guarded_break) {
            csane_control_issue(file, loop,
                                SL("STYLE-DO-WHILE-ZERO-COND-BREAK"),
                                "do { ... } while (0) has no conditional "
                                "break that exits the loop; use a block "
                                "or direct control flow");
        }
    }
}

/* A one-shot loop at the end of a function cannot provide shared work
 * after break. Neither a simple return nor a fixed flag set and return
 * require the artificial loop.
 * Inspect the original function tail so a conditional branch cannot make
 * later source statements disappear from the selected statement stream. */
void
csane_control_final_do_check(CsaneFile *file) {
    if (file->statements == NULL || file->toplevel == NULL) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(file->statements->items); i += 1) {
        CsaneStatement *stmt = &file->statements->items[i];
        CsaneTopItem *function = NULL;
        CsaneTokenView view;
        int32 end;
        int32 next;
        bool fixed_member_set = false;

        if (stmt->kind != CSANE_STMT_DO || stmt->function < 0
            || stmt->function >= ARRAY_LEN(file->toplevel->items)) {
            continue;
        }
        function = &file->toplevel->items[stmt->function];
        if (function->kind != CSANE_TOP_FUNCTION_DEFINITION
            || stmt->owner_region != function->owner_region
            || !csane_control_do_while_zero(file, stmt)) {
            continue;
        }
        if (stmt->body >= 0) {
            if (csane_control_flag_return_loop(file, i)) {
                csane_control_issue(file, stmt,
                                    SL("STYLE-FINAL-DO-WHILE-ZERO"),
                                    "do { ... } while (0) sets a flag before "
                                    "break solely for a following return; "
                                    "return directly instead");
                continue;
            }
        }
        if (stmt->parent >= 0
            || !csane_tokens_view(&view, file->tokens, function->body)) {
            continue;
        }
        end = csane_tokens_previous(&view, view.range.end);
        if (end < view.range.first
            || !TOKEN_IS(&file->tokens->tokens[end], "}")) {
            continue;
        }
        next = csane_tokens_next(&view, stmt->tokens.end - 1);
        if (next != end) {
            if (next < end
                && !TOKEN_IS(&file->tokens->tokens[next], "return")) {
                if (!csane_control_final_fixed_member_set(file, &view, &next)) {
                    continue;
                }
                fixed_member_set = true;
            }
            if (next >= end
                || !TOKEN_IS(&file->tokens->tokens[next], "return")) {
                continue;
            }
            next = csane_tokens_next(&view, next);
            if (next < end
                && !TOKEN_IS(&file->tokens->tokens[next], ";")) {
                next = csane_tokens_next(&view, next);
            }
            if (next >= end
                || !TOKEN_IS(&file->tokens->tokens[next], ";")
                || csane_tokens_next(&view, next) != end) {
                continue;
            }
        }
        if (fixed_member_set) {
            csane_control_issue(file, stmt, SL("STYLE-FINAL-DO-WHILE-ZERO"),
                                "do { ... } while (0) followed only by a "
                                "fixed member assignment and return; "
                                "use direct control flow");
        } else {
            csane_control_issue(file, stmt, SL("STYLE-FINAL-DO-WHILE-ZERO"),
                                "do { ... } while (0) at function end has no "
                                "shared work after break; "
                                "use direct control flow");
        }
    }
}

static bool
csane_control_condition_simple(CsaneFile *file, int32 open, int32 close) {
    Tokenization *tokens = file->tokens;
    CsaneTokenView view;
    TokenRange condition = {open + 1, close};
    int32 comparison = -1;
    int32 assignments = 0;

    if (!csane_tokens_view(&view, tokens, condition)) {
        return false;
    }

    condition = csane_tokens_unwrap(&view, condition);
    for (int32 i = condition.first; i < condition.end; i += 1) {
        Token *token = &tokens->tokens[i];

        if (TOKEN_IS(token, "&&") || TOKEN_IS(token, "||")
            || TOKEN_IS(token, "?") || TOKEN_IS(token, ":")) {
            break;
        }
        if (csane_control_comparator(token)) {
            if (comparison >= 0) {
                break;
            }
            comparison = i;
        }
    }
    if (comparison >= 0) {
        bool direct = true;
        for (int32 i = condition.first; i < condition.end; i += 1) {
            Token *token = &tokens->tokens[i];
            if (TOKEN_IS(token, "&&") || TOKEN_IS(token, "||")
                || TOKEN_IS(token, "?") || TOKEN_IS(token, ":")) {
                direct = false;
                break;
            }
            if (csane_control_comparator(token) && i != comparison) {
                direct = false;
                break;
            }
        }
        if (direct) {
            for (int32 i = csane_tokens_next(&view, condition.first - 1);
                 i < condition.end; i = csane_tokens_next(&view, i)) {
                if (i == comparison) {
                    return true;
                }

                if (token_is_open_delimiter(&tokens->tokens[i])) {
                    int32 match = csane_tokens_match(&view, i);
                    if (match < 0) {
                        break;
                    }
                    i = match;
                }
            }
        }
    }
    for (int32 i = condition.first; i < condition.end; i += 1) {
        Token *token = &tokens->tokens[i];
        if (csane_control_comparator(token) || TOKEN_IS(token, "&&")
            || TOKEN_IS(token, "||") || TOKEN_IS(token, "?")
            || TOKEN_IS(token, ":")) {
            return false;
        }
    }
    for (int32 i = csane_tokens_next(&view, condition.first - 1);
         i < condition.end; i = csane_tokens_next(&view, i)) {
        Token *token = &tokens->tokens[i];
        if (TOKEN_IS(token, ",")) {
            return false;
        }

        if (TOKEN_IS(token, "=")) {
            assignments += 1;
            if (assignments > 1) {
                return false;
            }
        }
        if (token_is_open_delimiter(token)) {
            int32 match = csane_tokens_match(&view, i);
            if (match < 0) {
                return false;
            }

            i = match;
        }
    }
    return true;
}

static bool
csane_control_is_return(CsaneFile *file, CsaneStatement *stmt) {
    int32 first;

    if (stmt->kind != CSANE_STMT_SIMPLE) {
        return false;
    }

    first = csane_control_first(file, stmt);
    return first >= 0 && TOKEN_IS(&file->tokens->tokens[first], "return");
}

static bool
csane_control_early_return_if(CsaneFile *file, CsaneStatement *stmt) {
    CsaneStatement *items = file->statements->items;
    CsaneStatement *body;

    if (stmt->kind != CSANE_STMT_IF || stmt->alternative >= 0
        || stmt->body < 0) {
        return false;
    }
    if (stmt->parent >= 0 && items[stmt->parent].kind == CSANE_STMT_ELSE) {
        return false;
    }

    body = &items[stmt->body];
    if (body->kind == CSANE_STMT_BLOCK) {
        return body->last_child >= 0
               && csane_control_is_return(file, &items[body->last_child]);
    }
    return csane_control_is_return(file, body);
}

static bool
csane_control_blank_between(Tokenization *tokens, int32 stmt_last,
                            int32 next_first) {
    char *text = tokens->text;
    bool in_block = false;
    bool in_line = false;
    int32 newlines = 0;
    Token *last = &tokens->tokens[stmt_last];
    int32 start = last->offset + last->len;
    int32 end = tokens->tokens[next_first].offset;

    for (int32 i = start; i < end;) {
        char c = text[i];
        if (in_line) {
            if (c == '\n') {
                in_line = false;
                newlines = 1;
            }
            i += 1;
            continue;
        }
        if (in_block) {
            if (c == '*' && i + 1 < end && text[i + 1] == '/') {
                in_block = false;
                newlines = 0;
                i += 2;
            } else {
                i += 1;
            }
            continue;
        }
        if (c == '/' && i + 1 < end && text[i + 1] == '/') {
            in_line = true;
            newlines = 0;
            i += 2;
        } else if (c == '/' && i + 1 < end && text[i + 1] == '*') {
            in_block = true;
            newlines = 0;
            i += 2;
        } else if (c == '\n') {
            newlines += 1;
            if (newlines >= 2) {
                return true;
            }

            i += 1;
        } else if (c == ' ' || c == '\t' || c == '\r') {
            i += 1;
        } else {
            newlines = 0;
            i += 1;
        }
    }
    return false;
}

static void
csane_control_early_return_pair(CsaneFile *file, CsaneStatement *stmt,
                                CsaneStatement *next, int32 **reported) {
    Tokenization *tokens = file->tokens;
    int32 stmt_last;
    int32 next_first;
    int32 r1;
    int32 r2;

    if (!csane_control_early_return_if(file, stmt)
        || next->kind == CSANE_STMT_CASE
        || next->kind == CSANE_STMT_DEFAULT
        || csane_control_early_return_if(file, next)
        || csane_control_is_return(file, next)) {
        return;
    }

    stmt_last = token_range_last_significant(tokens, stmt->tokens);
    next_first = csane_control_first(file, next);
    if (stmt_last < 0 || next_first < 0) {
        return;
    }

    r1 = csane_regions_at_token(file->regions, stmt_last);
    r2 = csane_regions_at_token(file->regions, next_first);
    if (r1 < 0 || r1 != r2
        || file->regions->items[r1].kind != CSANE_REGION_CODE) {
        return;
    }

    if (csane_control_blank_between(tokens, stmt_last, next_first)) {
        return;
    }

    for (int32 i = 0; i < ARRAY_LEN(*reported); i += 1) {
        if ((*reported)[i] == stmt_last) {
            return;
        }
    }

    ARRAY_PUSH(*reported, stmt_last);
    csane_rule_issue(file, tokens->tokens[stmt_last].offset,
                     SL("FMT-EARLY-RETURN-NEWLINE"),
                     "add an empty line after an early return if statement");
    return;
}

void
csane_control_check(CsaneFile *file) {
    int32 last_declaration = -1;

    if (file->statements == NULL || file->is_ryu
        || ENDS_WITH(file->path, file->path_len, ".meta.h")) {
        return;
    }

    csane_control_conditional_do_check(file);
    for (int32 stmt_i =
        0; stmt_i < ARRAY_LEN(file->statements->items); stmt_i += 1) {
        CsaneStatement *stmt = &file->statements->items[stmt_i];
        if (stmt->parent < 0) {
            CsaneTopItem *function = &file->toplevel->items[stmt->function];
            Tokenization *tokens = file->tokens;
            int32 first = stmt->tokens.first;
            int32 previous = tokenization_previous_significant(tokens, first);
            bool after_decl = last_declaration >= 0
                              && previous == last_declaration;
            bool leading = after_decl;

            if (previous == function->body.first) {
                int32 start = function->tokens.first;
                int32 end = function->body.end - 1;
                int32 lines = tokenization_token_location(tokens, end).line
                              - tokenization_token_location(tokens, start).line
                              + 1;
                leading = lines >= 30;
            }
            if (leading && stmt->kind == CSANE_STMT_SIMPLE
                && csane_declarations_variable_statement(file, stmt)) {
                last_declaration = stmt->tokens.end - 1;
            } else {
                if (after_decl
                    && !csane_control_blank_between(tokens, previous, first)) {
                    csane_control_issue(file, stmt, SL("FMT-DECL-NEWLINE"),
                                        "add an empty line after the leading "
                                        "variable declarations");
                }
                last_declaration = -1;
            }
        }
        /* The function body is level one. Braced and unbraced control
         * bodies each add one level; case labels and wrapped expressions
         * are not additional levels. Report only when entering level eight. */
        do {
            int32 level = 1;
            int32 child = stmt_i;
            bool new_scope = stmt->kind == CSANE_STMT_BLOCK;
            bool already_reported = false;

            if (!new_scope && stmt->parent >= 0) {
                CsaneStatement *parent = &file->statements->items[stmt->parent];
                new_scope = parent->body == stmt_i;
            }
            if (!new_scope) {
                break;
            }
            if (stmt->kind == CSANE_STMT_BLOCK) {
                level += 1;
            }
            for (int32 parent = stmt->parent; parent >= 0;
                 parent = file->statements->items[parent].parent) {
                CsaneStatement *owner = &file->statements->items[parent];

                if (owner->kind == CSANE_STMT_BLOCK
                    || (owner->body == child
                        && file->statements->items[child].kind
                           != CSANE_STMT_BLOCK
                        && !(owner->kind == CSANE_STMT_ELSE
                             && file->statements->items[child].kind
                                == CSANE_STMT_IF))) {
                    level += 1;
                }
                child = parent;
            }
            if (level != 8) {
                break;
            }
            /* Conditional-branch streams can include the same scope. */
            for (int32 i = 0; i < stmt_i; i += 1) {
                CsaneStatement *previous = &file->statements->items[i];
                if (previous->source.start == stmt->source.start
                    && previous->kind == stmt->kind) {
                    already_reported = true;
                    break;
                }
            }
            if (!already_reported) {
                csane_control_issue(file, stmt, SL("FMT-INDENT-DEPTH"),
                                    "indentation exceeds seven levels; "
                                    "reduce nesting with early exits, "
                                    "shared cleanup, goto for nested loops, "
                                    "or a helper function");
            }
        } while (false);
        do {
            CsaneFile *in_file = file;
            CsaneStatement *in_stmt = stmt;

            bool control = in_stmt->kind == CSANE_STMT_IF
                           || in_stmt->kind == CSANE_STMT_FOR
                           || in_stmt->kind == CSANE_STMT_WHILE
                           || in_stmt->kind == CSANE_STMT_DO
                           || in_stmt->kind == CSANE_STMT_SWITCH;
            CsaneStatement *alternative;
            CsaneStatement *body;

            /* Even an opaque body is definitely unbraced if its first token is
             * not '{'. An unrecognized expression must not hide this
             * violation. */
            if (control && in_stmt->body >= 0
                && !csane_control_block(in_file, in_stmt->body)
                && !(in_stmt->kind == CSANE_STMT_FOR
                     && csane_control_for_empty(in_file, in_stmt->body))) {
                csane_control_issue(in_file, in_stmt, SL("AST-BRACES"),
                                    "control body must use curly braces");
            }
            if (in_stmt->kind != CSANE_STMT_IF || in_stmt->alternative < 0) {
                break;
            }
            alternative = &in_file->statements->items[in_stmt->alternative];
            if (alternative->kind != CSANE_STMT_ELSE || alternative->body < 0) {
                break;
            }
            body = &in_file->statements->items[alternative->body];
            if (csane_control_block(in_file, alternative->body)
                || body->kind == CSANE_STMT_IF) {
                break;
            }
            csane_control_issue(in_file, alternative, SL("AST-BRACES"),
                                "else body must use curly braces");
        } while (false);
        do {
            int32 in_result_switch;
            int32 parent;
            int32 label_token;
            CsaneStatement *sw;
            int32 switch_token;
            int32 label_column;
            int32 switch_column;

            if (stmt->kind != CSANE_STMT_CASE
                && stmt->kind != CSANE_STMT_DEFAULT) {
                goto _i16_done;
            }
            do {
                CsaneFile *in_file = file;
                CsaneStatement *in_label = stmt;

                int32 closest = -1;
                for (int32 i =
                    0; i < ARRAY_LEN(in_file->statements->items); i += 1) {
                    CsaneStatement *candidate = &in_file->statements->items[i];
                    if (candidate->kind != CSANE_STMT_SWITCH
                        || candidate->function != in_label->function
                        || candidate->source.start >= in_label->source.start
                        || candidate->source.end <= in_label->source.start) {
                        continue;
                    }
                    if (closest < 0
                        || candidate->source.start
                           > in_file->statements->items[closest].source.start) {
                        closest = i;
                    }
                }
                in_result_switch = closest;
            } while (false);
            parent = in_result_switch;
            if (parent < 0) {
                goto _i16_done;
            }
            label_token = csane_control_first(file, stmt);
            sw = &file->statements->items[parent];
            switch_token = csane_control_first(file, sw);
            if (label_token < 0 || switch_token < 0) {
                goto _i16_done;
            }
            label_column = tokenization_token_location(file->tokens,
                                                       label_token).column;
            switch_column = tokenization_token_location(file->tokens,
                                                        switch_token).column;
            if (label_column != switch_column) {
                csane_control_issue(file, stmt, SL("AST-SWITCH-ALIGN"),
                                    "case/default must align with switch");
            }
            {
                int32 colon = stmt->tokens.end - 1;
                int32 next;

                if (colon < stmt->tokens.first
                    || !TOKEN_IS(&file->tokens->tokens[colon], ":")) {
                    goto _i16_done;
                }
                next = tokenization_next_significant(file->tokens, colon);
                if (next < 0
                    || tokenization_newline_between(file->tokens, colon,
                                                    next)) {
                    goto _i16_done;
                }
                if (TOKEN_IS(&file->tokens->tokens[next], "{")) {
                    int32 after =
                        tokenization_next_significant(file->tokens, next);
                    if (after >= 0
                        && tokenization_newline_between(file->tokens, next,
                                                        after)) {
                        goto _i16_done;
                    }
                }
                csane_control_issue(file, stmt, SL("FMT-CASE-NEWLINE"),
                                    "put a line break after "
                                    "case/default label");
            }
            _i16_done: ;
        } while (false);
        /* A standalone block needs a directly declared local variable and
         * should never encompass almost the entire function body. */
        if (stmt->kind == CSANE_STMT_BLOCK
            && (stmt->parent < 0
                || file->statements->items[stmt->parent].kind
                   == CSANE_STMT_BLOCK)
            && stmt->function >= 0
            && stmt->function < ARRAY_LEN(file->toplevel->items)
            && csane_control_first(file, stmt)
               != file->toplevel->items[stmt->function].body.first) {
            bool declares_variable = false;
            int32 first = csane_control_first(file, stmt);
            int32 pos = file->tokens->tokens[first].offset;
            char *source = file->tokens->text;
            int32 line;
            bool shared_block;
            TokenRange outer = file->toplevel->items[stmt->function].body;
            if (stmt->parent >= 0) {
                outer = file->statements->items[stmt->parent].tokens;
            }

            /* A shared block may follow an if/else header selected by
             * preprocessor branches. It is not an extra scope. */
            while (pos > 0 && is_space(source[pos - 1])) {
                pos -= 1;
            }
            line = pos;
            while (line > 0 && source[line - 1] != '\n') {
                line -= 1;
            }
            while (line < pos && char_is_horizontal_space(source[line])) {
                line += 1;
            }
            shared_block = BEGINS_WITH(source + line, pos - line, "#endif");
            if (!shared_block
                && csane_control_large_artificial_block(file, stmt)) {
                csane_control_issue(file, stmt,
                                    SL("AST-ARTIFICIAL-BLOCK-LARGE"),
                                    "standalone block exceeds 80% of "
                                    "enclosing function body");
            }
            for (int32 child = stmt->first_child; child >= 0;
                 child = file->statements->items[child].next_sibling) {
                CsaneStatement *inner = &file->statements->items[child];
                if (inner->kind == CSANE_STMT_SIMPLE
                    && csane_declarations_variable_statement(file, inner)) {
                    declares_variable = true;
                    break;
                }
            }
            /* Use the original tokens so statements in other preprocessor
             * branches are not mistaken for an empty surrounding scope. */
            if (!shared_block
                && tokenization_next_significant(file->tokens, outer.first)
                   == first
                && tokenization_next_significant(file->tokens,
                                                 stmt->tokens.end - 1)
                   == outer.end - 1) {
                csane_control_issue(file, stmt, SL("AST-ARTIFICIAL-BLOCK"),
                                    "remove the standalone block that is the "
                                    "only statement in its enclosing block");
            } else if (!declares_variable && !shared_block) {
                csane_control_issue(file, stmt,
                                    SL("AST-ARTIFICIAL-BLOCK"),
                                    "standalone block does not declare "
                                    "a local variable");
            }
        }
        do {
            bool _i23_result;
            bool _i23_predicate;
            bool _i22_result;
            bool _i22_predicate;
            bool _i21_predicate;
            int32 _i24_idx = stmt_i;

            Tokenization *tokens = file->tokens;
            CsaneTokenView view;
            int32 first;
            int32 last;
            int32 open;
            int32 close;
            int32 start;
            int32 end;
            int32 width;
            SourceLocation close_location;

            if (stmt->kind != CSANE_STMT_IF
                || !csane_tokens_view(&view, tokens, stmt->header)) {
                goto _i24_done;
            }
            for (int32 i = 0; i < _i24_idx; i += 1) {
                CsaneStatement *previous = &file->statements->items[i];

                if (previous->kind == CSANE_STMT_IF
                    && previous->header.first == stmt->header.first
                    && previous->header.end == stmt->header.end) {
                    goto _i24_done;
                }
            }
            csane_control_if_assignment_wrap(file, stmt);
            csane_control_if_comparator_wrap(file, stmt);
            csane_control_if_len_zero(file, stmt);
            first = token_range_first_significant(tokens, stmt->header);
            last = token_range_last_significant(tokens, stmt->header);
            if (first < 0 || last <= first) {
                goto _i24_done;
            }
            open = csane_tokens_next(&view, first);
            if (open >= last || !TOKEN_IS(&tokens->tokens[open], "(")) {
                goto _i24_done;
            }
            close = csane_tokens_match(&view, open);
            _i21_predicate = close != last;
            if (!_i21_predicate) {
                _i21_predicate = tokenization_token_location(tokens, open).line
                   == tokenization_token_location(tokens, close).line;
            }
            if (!_i21_predicate) {
                _i21_predicate = !csane_wrap_safe(file, first, last, true);
            }
            if (!_i21_predicate) {
                _i21_predicate = !csane_control_condition_simple(file, open,
                                                                 close);
            }
            if (_i21_predicate) {
                goto _i24_done;
            }
            start = tokens->tokens[first].offset;
            while (start > 0 && tokens->text[start - 1] != '\n') {
                start -= 1;
            }
            do {
                char *_i22_text = tokens->text;
                int32 _i22_keyword = tokens->tokens[first].offset;

                int32 i = start;

                while (i < _i22_keyword && _i22_text[i] == ' ') {
                    i += 1;
                }
                if (i == _i22_keyword) {
                    _i22_result = true;
                    goto _i22_done;
                }
                if (_i22_text[i] == '}') {
                    i += 1;
                    while (i < _i22_keyword && _i22_text[i] == ' ') {
                        i += 1;
                    }
                }
                if (i + 4 >= _i22_keyword || memcmp64(_i22_text + i, "else", 4)
                    || _i22_text[i + 4] != ' ') {
                    _i22_result = false;
                    goto _i22_done;
                }
                i += 4;
                while (i < _i22_keyword && _i22_text[i] == ' ') {
                    i += 1;
                }
                _i22_result = i == _i22_keyword;
                goto _i22_done;
                _i22_done: ;
            } while (false);
            _i22_predicate = !_i22_result;
            if (_i22_predicate) {
                goto _i24_done;
            }
            close_location = tokenization_token_location(tokens, close);
            end = tokenization_physical_line_end_offset(tokens,
                                                        close_location.line);
            while (end > 0 && (tokens->text[end - 1] == '\n'
                               || tokens->text[end - 1] == '\r')) {
                end -= 1;
            }
            do {
                char *_i23_text = tokens->text;
                Token *close_token = &tokens->tokens[close];
                int32 _i23_close_end = close_token->offset + close_token->len;

                int32 i = _i23_close_end;

                while (i < end && (_i23_text[i] == ' '
                    || _i23_text[i] == '\r')) {
                    i += 1;
                }
                if (i >= end || _i23_text[i] != '{') {
                    _i23_result = false;
                    goto _i23_done;
                }
                i += 1;
                while (i < end && (_i23_text[i] == ' '
                    || _i23_text[i] == '\r')) {
                    i += 1;
                }
                _i23_result = i == end;
                goto _i23_done;
                _i23_done: ;
            } while (false);
            _i23_predicate = !_i23_result;
            if (_i23_predicate) {
                goto _i24_done;
            }
            width = csane_wrap_flat_length(tokens->text, start, end,
                                           file->column_limit);
            if (width >= 0 && (file->column_limit <= 0
                               || width <= file->column_limit)) {
                csane_rule_issue(file, tokens->tokens[first].offset,
                                 SL("FMT-IF-WRAP"),
                                 "simple if header fits on one line");
            }
            _i24_done: ;
        } while (false);
    }
    /* A for header should not span lines when its unchanged text, joined
     * at whitespace boundaries, fits within the configured column limit.
     * Keep comments, directives, macro continuations and unusual trailers.
     */
    for (int32 stmt_i = 0; stmt_i < ARRAY_LEN(file->statements->items);
         stmt_i += 1) {
        CsaneStatement *stmt = &file->statements->items[stmt_i];
        Tokenization *tokens = file->tokens;
        CsaneTokenView view;
        int32 first;
        int32 last;
        int32 open;
        int32 close;
        int32 start;
        int32 end;
        int32 line_end;
        int32 tail;
        int32 width;
        bool prefix_is_indent = true;
        bool duplicate = false;

        if (stmt->kind != CSANE_STMT_FOR
            || !csane_tokens_view(&view, tokens, stmt->header)) {
            continue;
        }
        for (int32 i = 0; i < stmt_i; i += 1) {
            CsaneStatement *previous = &file->statements->items[i];
            if (previous->kind == CSANE_STMT_FOR
                && previous->header.first == stmt->header.first
                && previous->header.end == stmt->header.end) {
                duplicate = true;
                break;
            }
        }
        if (duplicate) {
            continue;
        }
        first = token_range_first_significant(tokens, stmt->header);
        last = token_range_last_significant(tokens, stmt->header);
        if (first < 0 || last <= first
            || !TOKEN_IS(&tokens->tokens[first], "for")) {
            continue;
        }
        open = csane_tokens_next(&view, first);
        if (open >= last || !TOKEN_IS(&tokens->tokens[open], "(")) {
            continue;
        }
        close = csane_tokens_match(&view, open);
        if (close != last
            || tokenization_token_location(tokens, first).line
               == tokenization_token_location(tokens, close).line
            || !csane_wrap_safe(file, first, last, true)) {
            continue;
        }
        start = tokens->tokens[first].offset;
        while (start > 0 && tokens->text[start - 1] != '\n') {
            start -= 1;
        }
        for (int32 i = start; i < tokens->tokens[first].offset; i += 1) {
            if (tokens->text[i] != ' ' && tokens->text[i] != '\t') {
                prefix_is_indent = false;
                break;
            }
        }
        if (!prefix_is_indent) {
            continue;
        }
        end = tokens->tokens[close].offset + tokens->tokens[close].len;
        line_end = end;
        while (line_end < tokens->text_len
               && tokens->text[line_end] != '\n') {
            line_end += 1;
        }
        while (line_end > end && (tokens->text[line_end - 1] == ' '
                                  || tokens->text[line_end - 1] == '\r')) {
            line_end -= 1;
        }
        tail = end;
        while (tail < line_end && tokens->text[tail] == ' ') {
            tail += 1;
        }
        if (tail < line_end) {
            if (tokens->text[tail] != '{' || tail + 1 != line_end) {
                continue;
            }
            end = tail + 1;
        }
        width = csane_wrap_flat_length(tokens->text, start, end,
                                       file->column_limit);
        if (width >= 0 && (file->column_limit <= 0
                           || width <= file->column_limit)) {
            csane_rule_issue(file, tokens->tokens[first].offset,
                             SL("FMT-FOR-WRAP"), "for header fits on one line");
        }
    }
    {
        CsaneStatements *statements = file->statements;
        int32 *reported = NULL;
        CsaneStatement *prev_root = NULL;

        for (int32 i = 0; i < ARRAY_LEN(statements->items); i += 1) {
            CsaneStatement *stmt = &statements->items[i];
            if (stmt->parent >= 0) {
                if (statements->items[stmt->parent].kind == CSANE_STMT_BLOCK
                    && stmt->next_sibling >= 0) {
                    CsaneStatement *next =
                        &statements->items[stmt->next_sibling];
                    if (next->next_sibling >= 0) {
                        csane_control_early_return_pair(file, stmt, next,
                                                        &reported);
                    }
                }
                continue;
            }
            if (prev_root && stmt->function == prev_root->function
                && stmt->owner_region == prev_root->owner_region) {
                csane_control_early_return_pair(file, prev_root, stmt,
                                                &reported);
            }
            prev_root = stmt;
        }
        ARRAY_FREE(reported);
    }
    csane_pointer_check(file);
    return;
}

#endif /* CSANECHECK_CONTROL_C */
