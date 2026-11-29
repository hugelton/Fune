#!/bin/sh
# fune-plugin-check on the examples (all must pass) and on deliberately broken plugins (each must fail with its message).
# usage: plugin_check_test.sh TOOL BEEP_SO PLUGIN_DIR BROKEN_DIR PYTHON WORKDIR REPO
tool=$1 beep=$2 plugdir=$3 brokendir=$4 py=$5 work=$6 repo=$7
mkdir -p "$work" || exit 1
fail=0
bad() { echo "FAIL: $*"; fail=1; }

for lib in "$beep" "$plugdir/fm2.so" "$plugdir/flat.so" "$plugdir/tilt.so" "$plugdir/../plugins_epiano/epiano.so"; do
  n=$(basename "$lib" .so)
  "$tool" "$lib" --quiet --json "$work/$n.json" --wav "$work/$n.wav" --shots "$work/shots_$n" || bad "$n should pass"
  "$py" -I -c "import json,sys; d=json.load(open(sys.argv[1])); assert d['pass'] and d['failed']==0 and d['rooms'][0]['accepted'] and d['rooms'][1]['accepted'] and d['plugin']['parameters'] and 'measure' in d and d['checks']" "$work/$n.json" || bad "$n json"
  test -s "$work/$n.wav" || bad "$n wav"
  ls "$work/shots_$n"/*.png >/dev/null 2>&1 || bad "$n shots"
done
"$tool" "$beep" --quiet --src "$repo/plugins/beep/beep.c" --json "$work/beep_src.json" || bad "beep with --src should pass"

# expect NAME WORDS...: the tool must exit non-zero and print every word
expect() {
  name=$1; shift
  out=$("$tool" "$brokendir/$name.so" 2>&1); rc=$?
  [ $rc -ne 0 ] || bad "$name should fail"
  for w in "$@"; do echo "$out" | grep -q -- "$w" || bad "$name: no '$w' in the output"; done
}
expect badid "not four printable characters" "REFUSED"
expect many "nparams is 21"
expect dup "share a label id"
expect silent "nothing comes out"
expect loud "full scale" "DC offset"
expect float "K_NEED_FLOAT" "fm1      REFUSED"
expect noentry "no exported function kreisel_plugin"
# a desktop-only plugin passes with --desktop-only
"$tool" "$brokendir/float.so" --quiet --desktop-only || bad "float with --desktop-only should pass"
# the JSON of a failure says why
"$tool" "$brokendir/dup.so" --quiet --json "$work/dup.json"
"$py" -I -c "import json,sys; d=json.load(open(sys.argv[1])); assert not d['pass'] and any(c['status']=='fail' for c in d['checks'])" "$work/dup.json" || bad "dup json"
# the source scan: a heap, a float and a divide in the render path are hinted
cat > "$work/hints.c" <<'EOC'
static void my_render(int *t, int n) { int i; float x = 0.5f; for (i = 0; i < n; i++) t[i] = t[i] / n + 3 / 4; (void)x; }
void f(void) { char *p = malloc(10); printf("x"); }
EOC
out=$("$tool" "$beep" --src "$work/hints.c" 2>&1)
for w in "float / double used" "'/' in my_render" "malloc" "printf" "heuristic"; do echo "$out" | grep -q -- "$w" || bad "hints: no '$w'"; done
exit $fail
