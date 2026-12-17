import 'package:flutter/foundation.dart';

/// Bật log `[perf]`. Mặc định bật ở debug/profile, tắt ở release; ép bằng
/// `--dart-define=PERF_LOG=true|false`. Là hằng số lúc build nên bản tắt bị
/// trình biên dịch bỏ hẳn phần in.
const bool kPerfLog = bool.fromEnvironment(
  'PERF_LOG',
  defaultValue: !kReleaseMode,
);

/// Đo thời gian từng chặng của một lượt chat, in ra console/logcat:
/// `[perf]  tổng ms  (+chặng ms)  nhãn`.
class TurnTimer {
  final Stopwatch _clock = Stopwatch()..start();
  int _lastMs = 0;
  int _round = 1;
  bool _awaitingModel = true;

  /// In một mốc. Đầu vào: nhãn. Đầu ra: một dòng log (không trả về gì).
  void mark(String label) {
    if (!kPerfLog) return;
    final now = _clock.elapsedMilliseconds;
    debugPrint(
      '[perf] ${'$now'.padLeft(6)} ms  (${'+${now - _lastMs}'.padLeft(7)} ms)'
      '  $label',
    );
    _lastMs = now;
  }

  /// Mốc model ra kết quả đầu tiên của vòng hiện tại; chỉ in một lần mỗi vòng.
  void modelOutput() {
    if (!_awaitingModel) return;
    _awaitingModel = false;
    mark('model ra kết quả đầu tiên (vòng $_round)');
  }

  /// Tool xong: vòng model kế tiếp bắt đầu.
  void toolDone(String name, {required bool failed}) {
    mark('tool $name xong${failed ? ' (lỗi)' : ''}');
    _round++;
    _awaitingModel = true;
  }

  /// Model chỉ hứa, vòng được chạy lại bắt buộc gọi tool.
  void retried() {
    mark('model chỉ hứa, chạy lại vòng $_round, bắt buộc gọi tool');
    _awaitingModel = true;
  }

  /// Model nói xong một tin.
  void modelDone({required bool isFinal}) {
    modelOutput();
    mark('model nói xong (vòng $_round, isFinal=$isFinal)');
  }
}
