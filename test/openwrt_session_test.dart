import 'dart:async';
import 'dart:io';
import 'dart:typed_data';

import 'package:chatbot/net/device_profile.dart';
import 'package:chatbot/net/openwrt_session.dart';
import 'package:dartssh2/dartssh2.dart';
import 'package:flutter_test/flutter_test.dart';

/// Socket giả: báo lỗi ngay, như khi điện thoại vừa rớt Wi-Fi của router.
class _AbortedSocket implements SSHSocket {
  final _in = StreamController<Uint8List>();
  final _out = StreamController<List<int>>();

  _AbortedSocket() {
    _out.stream.listen((_) {});
    _in.addError(const SocketException('Software caused connection abort'));
  }

  @override
  Stream<Uint8List> get stream => _in.stream;
  @override
  StreamSink<List<int>> get sink => _out.sink;
  @override
  Future<void> get done => _out.done;
  @override
  Future<void> close() async => _out.close();
  @override
  void destroy() => _out.close();
  @override
  Future<void> flush() async {}
}

void main() {
  test('close() trên phiên đã đứt vì lỗi socket không ném lỗi', () async {
    final client = SSHClient(_AbortedSocket(), username: 'root');
    unawaited(client.authenticated.catchError((_) {}));
    await client.done.catchError((_) {}); // chờ phiên thật sự chết vì lỗi

    final session = OpenWrtSession.forTesting(
      client,
      const DeviceProfile(
        id: 1,
        alias: 'vnpt',
        host: '<IP-board>',
        port: 22,
        username: 'root',
      ),
    );
    expect(session.isClosed, isTrue);
    await expectLater(session.close(), completes);
  });
}
