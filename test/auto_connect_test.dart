import 'package:chatbot/net/openwrt_session.dart';
import 'package:chatbot/net/tool_host.dart';
import 'package:flutter_test/flutter_test.dart';

/// ToolHost.ensureClient: tự kết nối trước khi tool router báo "chưa kết nối".
void main() {
  test('chưa gán autoConnect: báo lỗi connect_device như cũ', () async {
    final host = ToolHost();
    await expectLater(
      host.ensureClient(),
      throwsA(
        isA<OpenWrtException>().having(
          (e) => e.message,
          'message',
          contains('connect_device'),
        ),
      ),
    );
  });

  test('chưa kết nối: gọi autoConnect đúng một lần mỗi lần dùng', () async {
    final host = ToolHost();
    var calls = 0;
    // Giả lập "nhiều router": autoConnect không kết nối gì.
    host.autoConnect = () async => calls++;
    await expectLater(host.ensureClient(), throwsA(isA<OpenWrtException>()));
    expect(calls, 1);
    await expectLater(host.ensureClient(), throwsA(isA<OpenWrtException>()));
    expect(calls, 2);
  });

  test('tự kết nối lỗi: lỗi thật được chuyển cho model', () async {
    final host = ToolHost();
    host.autoConnect = () async => throw OpenWrtException('SSH timeout');
    await expectLater(
      host.ensureClient(),
      throwsA(
        isA<OpenWrtException>().having(
          (e) => e.message,
          'message',
          contains('SSH timeout'),
        ),
      ),
    );
  });
}
