import 'package:chatbot/llm/llm_service.dart';
import 'package:flutter_test/flutter_test.dart';

/// File cache prompt (KV cache lưu ra đĩa) và warm-up.
void main() {
  test('tên file cache gắn với file model và cỡ ngữ cảnh', () {
    expect(
      promptCacheFileName(kDefaultModelSource),
      'qwen2.5-3b-instruct-q4_k_m.gguf.ctx$kContextSize.state',
    );
    // Model khác thì file khác: state chỉ nạp được vào đúng model đã lưu.
    expect(
      promptCacheFileName(kModel3bSmaller),
      isNot(promptCacheFileName(kDefaultModelSource)),
    );
  });

  test('tên file chỉ có ký tự an toàn', () {
    expect(
      promptCacheFileName('hf://a/b/../x y:z?.gguf'),
      matches(RegExp(r'^[A-Za-z0-9._-]+$')),
    );
  });

  test('warm-up khi model chưa nạp: không làm gì, không khoá engine', () async {
    final llm = LlmService();
    await llm.warmUp(const [], const []);
    expect(llm.isWarmingUp, isFalse);
    expect(llm.turnInProgress, isFalse);
    await llm.waitForWarmUp(); // xong ngay
  });
}
