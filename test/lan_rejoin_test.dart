import 'dart:async';

import 'package:chatbot/net/network_apply_flow.dart';
import 'package:chatbot/net/tool_host.dart';
import 'package:chatbot/ui/lan_rejoin_dialog.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';

void main() {
  group('lanHealthDeadline', () {
    test('tính theo đồng hồ máy này: mốc gửi preview + 300 s − 5 s', () {
      final sent = DateTime(2026, 12, 17, 14, 8, 21);
      expect(
        lanHealthDeadline(sent),
        sent.add(const Duration(seconds: 295)),
      );
    });

    test('board chậm 5 ngày vẫn còn gần 5 phút để kết nối lại', () async {
      // Lỗi cũ: epoch hạn chót của board (chậm ~5 ngày) đem so với giờ điện
      // thoại nên đã "hết hạn" ngay, vòng kết nối lại không chạy lần nào.
      final now = DateTime.now();
      final boardDeadline = now
          .subtract(const Duration(days: 5))
          .add(const Duration(seconds: 300));
      expect(boardDeadline.isBefore(now), isTrue);

      DateTime? used;
      final result = await runApprovedNetworkApply(
        applyEnabled: true,
        approved: true,
        proto: 'static',
        planToken: 'p' * 64,
        previewHealthToken: 'h' * 64,
        previewDeadline: lanHealthDeadline(now),
        apply: (_) async => {},
        reconnectAndConfirmHealth:
            ({required healthToken, required deadline}) async {
              used = deadline;
              return DateTime.now().isBefore(deadline);
            },
      );

      expect(result.status, 'confirmed');
      final left = used!.difference(DateTime.now());
      expect(left, greaterThan(const Duration(seconds: 280)));
      expect(left, lessThanOrEqualTo(const Duration(seconds: 295)));
    });
  });

  group('hộp thoại kết nối lại sau khi đổi IP LAN', () {
    late bool? closedWith;
    late Completer<bool> loop;

    Future<void> open(WidgetTester tester) async {
      closedWith = null;
      loop = Completer<bool>();
      final request = LanRejoinRequest(
        deviceAlias: 'vnpt',
        newHost: '192.168.88.1',
        deadline: DateTime.now().add(const Duration(minutes: 4)),
        result: loop.future,
      );
      await tester.pumpWidget(
        MaterialApp(
          home: Builder(
            builder: (context) => TextButton(
              onPressed: () async =>
                  closedWith = await showLanRejoinDialog(context, request),
              child: const Text('open'),
            ),
          ),
        ),
      );
      await tester.tap(find.text('open'));
      // Có vòng quay tiến trình nên không dùng pumpAndSettle.
      await tester.pump();
      await tester.pump(const Duration(milliseconds: 300));
    }

    testWidgets('hiện IP mới và hướng dẫn tắt/bật Wi-Fi', (tester) async {
      await open(tester);
      expect(find.textContaining('192.168.88.1'), findsOneWidget);
      expect(find.textContaining('tắt Wi-Fi rồi bật lại'), findsOneWidget);
      loop.complete(false);
      await tester.pump();
      await tester.pump(const Duration(milliseconds: 300));
    });

    testWidgets('tự đóng khi router đã xác nhận', (tester) async {
      await open(tester);
      loop.complete(true);
      await tester.pump();
      await tester.pump(const Duration(milliseconds: 300));
      expect(find.text('Kết nối lại router'), findsNothing);
      expect(closedWith, isTrue);
    });

    testWidgets('bấm "Dừng chờ" trả false', (tester) async {
      await open(tester);
      await tester.tap(find.text('Dừng chờ'));
      await tester.pump();
      await tester.pump(const Duration(milliseconds: 300));
      expect(closedWith, isFalse);
      expect(find.text('Kết nối lại router'), findsNothing);
      loop.complete(false); // whenComplete sau khi đóng không được lỗi.
      await tester.pump();
    });
  });
}
