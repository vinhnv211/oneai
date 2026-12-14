import 'package:chatbot/net/agent_protocol.dart';
import 'package:chatbot/net/validation.dart';
import 'package:chatbot/net/wifi_change_flow.dart';
import 'package:flutter_test/flutter_test.dart';

/// Ghi lại mọi lời gọi tới router giả, để test kiểm được cái gì đã chạy.
class _FakeRouter {
  _FakeRouter({this.previewReply, this.applyReply, this.applyError});

  final Map<String, dynamic>? previewReply;
  final Map<String, dynamic>? applyReply;
  final AgentErrorException? applyError;
  AgentErrorException? previewError;
  bool rejoinAnswer = true;
  bool healthAnswer = true;

  final previews = <Map<String, dynamic>>[];
  final applies = <Map<String, dynamic>>[];
  final rejoins = <({String? ssid, DateTime deadline})>[];
  final healths = <({String token, String? ssid})>[];

  Future<WifiChangeOutcome> run(
    WifiChangeInput? input, {
    bool applyEnabled = true,
    DateTime? now,
  }) => runApprovedWifiChange(
    applyEnabled: applyEnabled,
    input: input,
    now: () => now ?? DateTime(2026, 12, 11, 10),
    preview: (arguments) async {
      previews.add(arguments);
      final error = previewError;
      if (error != null) throw error;
      return previewReply ?? _goodPreview;
    },
    apply: (arguments) async {
      applies.add(arguments);
      final error = applyError;
      if (error != null) throw error;
      return applyReply;
    },
    awaitRejoin: ({required newSsid, required deadline}) async {
      rejoins.add((ssid: newSsid, deadline: deadline));
      return rejoinAnswer;
    },
    confirmHealth:
        ({
          required healthToken,
          required expectedSsid,
          required deadline,
        }) async {
          healths.add((token: healthToken, ssid: expectedSsid));
          return healthAnswer;
        },
  );
}

final _planToken = 'a' * 64;
final _healthToken = 'b' * 64;
final _goodPreview = <String, dynamic>{
  'plan_token': _planToken,
  'health_token': _healthToken,
  'health_window_seconds': 180,
};
const _pending = {'status': 'pending_health_confirmation'};
const _both = WifiChangeInput(ssid: 'NhaMoi', password: 'secret123');

void main() {
  group(
    'runApprovedWifiChange: không bao giờ chạm router khi chưa được phép',
    () {
      test('người dùng hủy hộp thoại', () async {
        final router = _FakeRouter();
        final outcome = await router.run(null);

        expect(outcome.status, 'cancelled');
        expect(router.previews, isEmpty);
        expect(router.applies, isEmpty);
      });

      test('app chưa bật áp dụng', () async {
        final router = _FakeRouter();
        final outcome = await router.run(_both, applyEnabled: false);

        expect(outcome.status, 'apply_disabled');
        expect(router.previews, isEmpty);
      });

      test('dữ liệu sai luật agent bị chặn trước preview', () async {
        for (final input in const [
          WifiChangeInput(),
          WifiChangeInput(ssid: ''),
          WifiChangeInput(ssid: 'Nhà Tôi'),
          WifiChangeInput(ssid: r'a$b'),
          WifiChangeInput(password: 'short'),
        ]) {
          final router = _FakeRouter();
          final outcome = await router.run(input);

          expect(outcome.status, 'invalid_input', reason: '$input');
          expect(router.previews, isEmpty, reason: '$input');
        }
      });
    },
  );

  group('runApprovedWifiChange: preview', () {
    test('gửi target all, chỉ kèm những gì người dùng đổi', () async {
      final router = _FakeRouter(applyReply: _pending);
      await router.run(const WifiChangeInput(ssid: 'NhaMoi'));
      await router.run(const WifiChangeInput(password: 'secret123'));

      expect(router.previews, [
        {'target': 'all', 'ssid': 'NhaMoi'},
        {'target': 'all', 'password': 'secret123'},
      ]);
    });

    test('router từ chối preview thì không apply', () async {
      final router = _FakeRouter()
        ..previewError = AgentErrorException('tool_failed', 'x');
      final outcome = await router.run(_both);

      expect(outcome.status, 'preview_failed');
      expect(router.applies, isEmpty);
    });

    test('token sai dạng thì dừng, không apply', () async {
      final router = _FakeRouter(
        previewReply: {..._goodPreview, 'plan_token': 'ngắn'},
      );

      await expectLater(
        router.run(_both),
        throwsA(isA<AgentProtocolException>()),
      );
      expect(router.applies, isEmpty);
    });
  });

  group('runApprovedWifiChange: apply và xác nhận', () {
    test('thành công: apply một lần, chờ kết nối lại, rồi confirm', () async {
      final start = DateTime(2026, 12, 11, 10);
      final router = _FakeRouter(applyReply: _pending);
      final outcome = await router.run(_both, now: start);

      expect(outcome.status, 'confirmed');
      expect(router.applies, [
        {'plan_token': _planToken, 'confirmed': true},
      ]);
      expect(router.rejoins.single.ssid, 'NhaMoi');
      // Hạn = mốc trước apply + 180s − 5s dự phòng.
      expect(
        router.rejoins.single.deadline,
        start.add(const Duration(seconds: 175)),
      );
      expect(router.healths.single, (token: _healthToken, ssid: 'NhaMoi'));
    });

    test('kết quả cho model không chứa mật khẩu hay token', () async {
      final router = _FakeRouter(applyReply: _pending);
      final json = (await router.run(_both)).toModelJson().toString();

      expect(json, isNot(contains('secret123')));
      expect(json, isNot(contains(_planToken)));
      expect(json, isNot(contains(_healthToken)));
      expect(_both.toString(), isNot(contains('secret123')));
    });

    test('mất phản hồi apply vẫn đi tiếp tới bước chờ kết nối lại', () async {
      final router = _FakeRouter(applyReply: null);
      final outcome = await router.run(_both);

      expect(outcome.status, 'confirmed');
      expect(router.rejoins, hasLength(1));
    });

    test('router báo lỗi apply thì không chờ, không confirm', () async {
      final router = _FakeRouter(
        applyError: AgentErrorException('tool_failed', 'x'),
      );
      final outcome = await router.run(_both);

      expect(outcome.status, 'apply_failed');
      expect(router.rejoins, isEmpty);
      expect(router.healths, isEmpty);
    });

    test('người dùng báo không kết nối được thì không confirm', () async {
      final router = _FakeRouter(applyReply: _pending)..rejoinAnswer = false;
      final outcome = await router.run(_both);

      expect(outcome.status, 'rollback_pending');
      expect(router.healths, isEmpty);
    });

    test('confirm thất bại không bao giờ báo thành công', () async {
      final router = _FakeRouter(applyReply: _pending)..healthAnswer = false;
      final outcome = await router.run(_both);

      expect(outcome.status, 'health_confirmation_failed');
    });
  });

  group('luật SSID và mật khẩu giống agent', () {
    test('SSID', () {
      expect(wifiSsidProblem('Oneai22'), isNull);
      expect(wifiSsidProblem('a' * 32), isNull);
      expect(wifiSsidProblem(''), isNotNull);
      expect(wifiSsidProblem('a' * 33), isNotNull);
      expect(wifiSsidProblem('Nhà'), isNotNull);
      for (final bad in ['"', r'$', '`', r'\']) {
        expect(wifiSsidProblem('a${bad}b'), isNotNull, reason: bad);
      }
    });

    test('mật khẩu', () {
      expect(wifiPasswordProblem('12345678'), isNull);
      expect(wifiPasswordProblem('a' * 63), isNull);
      expect(wifiPasswordProblem('1234567'), isNotNull);
      expect(wifiPasswordProblem('a' * 64), isNotNull);
      expect(wifiPasswordProblem('pass word!'), isNull);
      expect(wifiPasswordProblem('mật khẩu1'), isNotNull);
    });
  });
}
