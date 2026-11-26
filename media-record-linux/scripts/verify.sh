#!/usr/bin/env bash
# 端到端自检：不需要摄像头，用合成源验证「采集 → 编码 → 封装 → 退出」全链路。
# 真实摄像头请在桌面会话中另测：./vidrec --list-formats && ./vidrec --duration 10
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT" || exit 1

BIN=./vidrec
WORK=out/verify
FAIL=0

pass() { printf '  \033[32m[PASS]\033[0m %s\n' "$*"; }
fail() { printf '  \033[31m[FAIL]\033[0m %s\n' "$*"; FAIL=1; }
info() { printf '\n\033[1m== %s\033[0m\n' "$*"; }

probe() { ffprobe -v error "$@" 2>/dev/null; }

info "1. 构建与依赖"
if make -s check >/dev/null 2>&1 && make -s >/dev/null 2>&1; then
  pass "make 构建成功"
else
  fail "构建失败"
  exit 1
fi

info "2. 命令行"
if "$BIN" --help | grep -q -- '--out FILE'; then pass "--help 可用"; else fail "--help 输出异常"; fi
if "$BIN" --bogus >/dev/null 2>&1; then fail "非法选项应返回非 0"; else pass "非法选项被拒绝"; fi
if "$BIN" --width 1281 >/dev/null 2>&1; then fail "奇数宽度应被拒绝"; else pass "参数校验生效"; fi

info "3. 端到端录制（合成源 + 合成音，3 秒）"
rm -rf "$WORK"; mkdir -p "$WORK"
if "$BIN" --source test --out "$WORK/e2e.mp4" --duration 3 >"$WORK/e2e.log" 2>&1; then
  pass "录制进程正常退出"
else
  fail "录制进程退出码非 0"
fi

if [[ -s "$WORK/e2e.mp4" ]]; then pass "输出文件非空"; else fail "输出文件缺失"; fi

CODECS="$(probe -show_entries stream=codec_name -of csv=p=0 "$WORK/e2e.mp4" | paste -sd, -)"
[[ "$CODECS" == "h264,aac" ]] && pass "流: h264 + aac" || fail "流不符: $CODECS"

DUR="$(probe -show_entries format=duration -of csv=p=0 "$WORK/e2e.mp4")"
awk -v d="$DUR" 'BEGIN{exit !(d>2.5 && d<4.0)}' && pass "时长 ${DUR}s" || fail "时长异常: $DUR"

FRAMES="$(probe -select_streams v:0 -show_entries stream=nb_frames -of csv=p=0 "$WORK/e2e.mp4")"
awk -v n="$FRAMES" 'BEGIN{exit !(n>=85 && n<=95)}' && pass "视频帧数 $FRAMES (~90)" || fail "视频帧数异常: $FRAMES"

if ffmpeg -v error -i "$WORK/e2e.mp4" -f null - 2>"$WORK/decode.log"; then
  pass "整段解码无错误"
else
  fail "解码报错: $(head -2 "$WORK/decode.log")"
fi

if probe -show_entries stream=start_time -of csv=p=0 "$WORK/e2e.mp4" | awk 'BEGIN{ok=1} $1!="0.000000"{ok=0} END{exit !ok}'; then
  pass "两条流都从 0 开始（A/V 对齐）"
else
  fail "流起始时间不为 0"
fi

info "4. SIGINT 优雅退出"
"$BIN" --source test --out "$WORK/sigint.mp4" >"$WORK/sigint.log" 2>&1 &
PID=$!
sleep 2.5
kill -INT "$PID" 2>/dev/null
wait "$PID"
RC=$?
[[ $RC -eq 0 ]] && pass "SIGINT 后退出码 0" || fail "SIGINT 后退出码 $RC"
if ffmpeg -v error -i "$WORK/sigint.mp4" -f null - 2>/dev/null; then
  pass "中断后的文件仍可完整解码（trailer 已写入）"
else
  fail "中断后的文件损坏"
fi

info "5. 异常路径"
"$BIN" --device /dev/video_does_not_exist >"$WORK/baddev.log" 2>&1
[[ $? -ne 0 ]] && pass "设备不存在时返回非 0" || fail "设备不存在时未报错"
grep -q '打开 /dev/video_does_not_exist 失败' "$WORK/baddev.log" && pass "错误信息明确" || fail "错误信息不明确"

"$BIN" --source test --no-audio --out "$WORK/noaudio.mp4" --duration 2 >/dev/null 2>&1
NSTREAM="$(probe -show_entries stream=codec_type -of csv=p=0 "$WORK/noaudio.mp4" | wc -l)"
[[ "$NSTREAM" -eq 1 ]] && pass "--no-audio 只产出视频流" || fail "--no-audio 流数量异常: $NSTREAM"

echo
if [[ $FAIL -eq 0 ]]; then
  printf '\033[32m全部通过\033[0m\n'
else
  printf '\033[31m存在失败项\033[0m\n'
fi
exit "$FAIL"
