#!/bin/sh -e

# shellcheck disable=SC2086
# shellcheck disable=SC2034

dir=$(dirname "$(readlink -f "$0")")
cd "$dir" || exit

# Bootstrap the native dependency tool independently of shared build helpers.
if [ "$#" -eq 2 ] && [ "$1" = build ] && [ "$2" = cdepends ]; then
    mkdir -p bin
    ${HOST_CC:-cc} ${HOST_CPPFLAGS:-} ${HOST_CFLAGS:--O2} -std=c11 \
        -I. -Icbase cdepends/main.c -o bin/cdepends ${HOST_LDFLAGS:-} \
        -lm -static
    exit 0
fi

# shellcheck source=./cbase/common.sh
. "./cbase/common.sh"

script=$(basename "$0")
common_build_parse_args "$@"

common_build_tags

case "$mode" in
build|callgrind|check|debug|debug-fast|fast_feedback|install|perf|test)
    ;;
*)
    common_build_unknown_mode
    ;;
esac

common_build_print_invocation "$script"

if [ "$mode" = perf ]; then
    if [ "$(uname -s)" != Linux ]; then
        error "perf mode requires Linux.\n"
        exit 1
    fi
    if ! common_command_exists perf; then
        error "perf is required for perf mode.\n"
        exit 1
    fi
fi

if [ "$mode" = install ]; then
    PREFIX="${PREFIX:-/usr/local}"
    DESTDIR="${DESTDIR:-}"
    case "$PREFIX" in
    /*)
        ;;
    *)
        error "PREFIX must be an absolute path: %s\n" "$PREFIX"
        exit 1
        ;;
    esac
fi

CC=$(common_get_compiler "$mode")
CPPFLAGS="$CPPFLAGS -I. -Icbase"
CFLAGS="$CFLAGS -std=c11"
LDFLAGS="$LDFLAGS -lm"

case "$mode" in
callgrind)
    CFLAGS="$CFLAGS -g3 -O2"
    CPPFLAGS="$CPPFLAGS -DDEBUGGING=0"
    ;;
check)
    (
        common_build_run_analyzers fast_feedback
    )
    echo "static analysis finished."
    exit
    ;;
debug|test)
    CFLAGS="$CFLAGS -g3"
    CPPFLAGS="$CPPFLAGS -DDEBUGGING=1"
    ;;
debug-fast)
    CFLAGS="$CFLAGS -g2 -O2 -flto"
    CFLAGS="$CFLAGS -fsanitize-trap=undefined"
    CPPFLAGS="$CPPFLAGS -DDEBUGGING=1"
    ;;
build|perf)
    LDFLAGS="$LDFLAGS -static"
    CFLAGS="$CFLAGS -g3 -O2 -flto"
    if [ "$mode" = perf ]; then
        CFLAGS="$CFLAGS -fno-omit-frame-pointer"
    fi
    CPPFLAGS="$CPPFLAGS -DDEBUGGING=0"
    ;;
install)
    CFLAGS="$CFLAGS -g -O2 -flto"
    CPPFLAGS="$CPPFLAGS -DDEBUGGING=0"
    ;;
fast_feedback)
    CPPFLAGS="$CPPFLAGS -DDEBUGGING=0"
    ;;
esac

mkdir -p bin
# One translation unit keeps the shared cbase/cmeta implementation model.
# Do not execute csanecheck while bootstrapping its own binary.
# shellcheck disable=SC2086

case "$mode" in
build|callgrind|debug|fast_feedback|debug-fast|perf)
    trace_on
    if [ "$mode" = build ] && [ "${CC##*/}" = tcc ]; then
        tcc_libdir=$($CC -print-search-dirs | sed -n 's/^install: //p')
        $CC $CPPFLAGS $CFLAGS -c -o bin/csanecheck.o csanecheck/main.c
        ${TCC_LINK_CC:-cc} -o bin/csanecheck bin/csanecheck.o $LDFLAGS \
            "$tcc_libdir/libtcc1.a"
        rm -f bin/csanecheck.o
        $CC $CPPFLAGS $CFLAGS -c -o bin/cdepends.o cdepends/main.c
        ${TCC_LINK_CC:-cc} -o bin/cdepends bin/cdepends.o $LDFLAGS \
            "$tcc_libdir/libtcc1.a"
        rm -f bin/cdepends.o
    else
        $CC $CPPFLAGS $CFLAGS -o bin/csanecheck csanecheck/main.c $LDFLAGS
        $CC $CPPFLAGS $CFLAGS -o bin/cdepends   cdepends/main.c   $LDFLAGS
    fi
    if [ "$mode" != perf ]; then
        cp -f bin/csanecheck cbase/csanecheck
        cp -f bin/cdepends   cbase/cdepends
    fi
    trace_off
    ;;
*)
    ;;
esac

if [ "$mode" = callgrind ]; then
    if ! common_command_exists valgrind; then
        error "valgrind is required for callgrind mode.\n"
        exit 1
    fi

    callgrind_out=${CALLGRIND_OUT:-profile.callgrind}
    rm -f "$callgrind_out" "${callgrind_out}.txt"

    trace_on

    set +e
    valgrind --tool=callgrind --smc-check=none \
        --callgrind-out-file="$callgrind_out" \
        --dump-instr=yes \
        $CALLGRIND_FLAGS \
        bin/csanecheck $CALLGRIND_ARGS
    csanecheck_status=$?
    set -e
    if [ "$csanecheck_status" -gt 1 ]; then
        exit "$csanecheck_status"
    fi
    python3 cbase/callgrind-parse.py "$callgrind_out" > "${callgrind_out}.txt"

    trace_off

    echo "$callgrind_out"
    exit
fi

if [ "$mode" = install ]; then
    trace_on
    if [ -z "$target" ] || [ "$target" = csanecheck ]; then
        if [ ! -x bin/csanecheck ]; then
            ./build.sh build
        fi
        install -Dm755 bin/csanecheck "${DESTDIR}${PREFIX}/bin/csanecheck"
        cp -f bin/csanecheck cbase/csanecheck
    fi
    if [ -z "$target" ] || [ "$target" = cdepends ]; then
        ./build.sh build cdepends
        install -Dm755 bin/cdepends "${DESTDIR}${PREFIX}/bin/cdepends"
        cp -f bin/cdepends cbase/cdepends
    fi
    trace_off
fi

if [ "$mode" = test ]; then
    if [ -z "$target" ] || [ "$target" = csanecheck ]; then
        # The Python tests execute bin/csanecheck directly. Never use a
        # leftover binary from a previous build when testing new rules.
        trace_on
        $CC $CPPFLAGS $CFLAGS -o bin/csanecheck csanecheck/main.c $LDFLAGS
        cp -f bin/csanecheck cbase/csanecheck
        trace_off
    fi
    TEST_MAXDEPTH=1 common_test "$target" .
    if [ -z "$target" ] || [ "$target" = csanecheck ]; then
        python3 -m unittest discover -s csanecheck/tests -p 'test_*.py' -v
    fi
fi

if [ "$mode" = perf ]; then
    perf_exe="bin/csanecheck"
    perf_base=${perf_exe##*/}
    shift
    perf_out=${PERF_OUT:-${perf_base}.perf}
    perf_flags=${PERF_FLAGS:--F 999 -e cycles:u --call-graph fp}
    perf_stat_flags=${PERF_STAT_FLAGS:--r 2 -d -d}
    mkdir -p "$(dirname "$perf_out")"
    rm -f "$perf_out.data" "$perf_out.flat.txt" \
        "$perf_out.inclusive.txt" "$perf_out.callgraph.txt"

    trace_on
    perf record $perf_flags -o "$perf_out.data" \
        -- "$perf_exe" $PERF_ARGS "$@"
    perf report --stdio -i "$perf_out.data" --no-children \
        --sort=dso,symbol --percent-limit=0.1 -g none \
        > "$perf_out.flat.txt"
    perf report --stdio -i "$perf_out.data" --children \
        --sort=dso,symbol --percent-limit=0.5 -g none \
        > "$perf_out.inclusive.txt"
    perf report --stdio -i "$perf_out.data" --children \
        --percent-limit=1 -g graph,0.5,caller \
        > "$perf_out.callgraph.txt"
    trace_off
    printf '%s\n' "$perf_out.data" "$perf_out.flat.txt" \
        "$perf_out.inclusive.txt" "$perf_out.callgraph.txt"
    symbols=$(awk -v dso="$perf_base" '
        $1 ~ /^[0-9]+(\.[0-9]+)?%$/ && $2 == dso && \
                $3 == "[.]" && \
                $4 ~ /^[[:alpha:]_][[:alnum:]_.]*$/ {
            print $4
            if (++count == 10) exit
        }
    ' "$perf_out.flat.txt")
    for symbol in $symbols; do
        annotation="$perf_out.$symbol.annotate.txt"
        perf annotate --stdio --source -i "$perf_out.data" \
            "$symbol" > "$annotation"
        printf '%s\n' "$annotation"
    done

    if [ "${PERF_STAT:-1}" != 0 ]; then
        rm -f "$perf_out.stat.txt"
        trace_on
        perf stat $perf_stat_flags -o "$perf_out.stat.txt" \
            -- "$perf_exe" $PERF_ARGS "$@"
        trace_off
        echo "$perf_out.stat.txt"
    fi
fi
