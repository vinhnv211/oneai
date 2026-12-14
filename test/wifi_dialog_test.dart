import 'package:chatbot/net/tool_host.dart';
import 'package:chatbot/net/wifi_change_flow.dart';
import 'package:chatbot/ui/wifi_change_dialog.dart';
import 'package:chatbot/ui/wifi_rejoin_dialog.dart';
import 'package:flutter/material.dart';
import 'package:flutter_test/flutter_test.dart';

/// Dựng một màn hình có nút "open" gọi [open] khi bấm.
Widget _host(Future<void> Function(BuildContext context) open) => MaterialApp(
  home: Builder(
    builder: (context) =>
        TextButton(onPressed: () => open(context), child: const Text('open')),
  ),
);

const _request = WifiChangeRequest(
  deviceAlias: 'oneai',
  currentSsids: {'rax0': 'Oneai22', 'ra0': 'Oneai22'},
);

void main() {
  group('hộp thoại nhập Wi-Fi', () {
    late WifiChangeInput? result;

    Future<void> open(WidgetTester tester, WifiChangeRequest request) async {
      result = null;
      await tester.pumpWidget(
        _host((context) async {
          result = await showWifiChangeDialog(context, request);
        }),
      );
      await tester.tap(find.text('open'));
      await tester.pumpAndSettle();
    }

    VoidCallback? applyButton(WidgetTester tester) => tester
        .widget<FilledButton>(find.widgetWithText(FilledButton, 'Áp dụng'))
        .onPressed;

    Future<void> type(WidgetTester tester, int field, String text) async {
      await tester.enterText(find.byType(TextField).at(field), text);
      await tester.pump();
    }

    testWidgets('chưa đổi gì hoặc tên sai luật thì không cho áp dụng', (
      tester,
    ) async {
      await open(tester, _request);
      expect(applyButton(tester), isNull);

      await type(tester, 0, 'Nhà');
      expect(applyButton(tester), isNull);
      expect(find.textContaining('không dùng'), findsOneWidget);
    });

    testWidgets('đổi tên và mật khẩu, mật khẩu phải khớp', (tester) async {
      await open(tester, _request);
      await type(tester, 0, 'NhaMoi');
      await tester.tap(find.text('Đổi mật khẩu'));
      await tester.pump();
      await type(tester, 1, 'secret123');
      await type(tester, 2, 'secret124');
      expect(applyButton(tester), isNull);

      await type(tester, 2, 'secret123');
      await tester.tap(find.text('Áp dụng'));
      await tester.pumpAndSettle();

      expect(result?.ssid, 'NhaMoi');
      expect(result?.password, 'secret123');
    });

    testWidgets('chỉ đổi mật khẩu thì không gửi SSID', (tester) async {
      await open(
        tester,
        const WifiChangeRequest(
          deviceAlias: 'oneai',
          currentSsids: {'rax0': 'Oneai22', 'ra0': 'Oneai22'},
          passwordRequested: true,
        ),
      );
      await type(tester, 1, 'secret123');
      await type(tester, 2, 'secret123');
      await tester.tap(find.text('Áp dụng'));
      await tester.pumpAndSettle();

      expect(result?.ssid, isNull);
      expect(result?.password, 'secret123');
    });

    testWidgets('bấm Hủy trả về null', (tester) async {
      await open(tester, _request);
      await tester.tap(find.text('Hủy'));
      await tester.pumpAndSettle();

      expect(result, isNull);
    });
  });

  group('hộp thoại chờ kết nối lại', () {
    late bool? result;

    Future<void> open(WidgetTester tester, Duration left) async {
      result = null;
      await tester.pumpWidget(
        _host((context) async {
          result = await showWifiRejoinDialog(
            context,
            WifiRejoinRequest(
              deviceAlias: 'oneai',
              newSsid: 'NhaMoi',
              passwordChanged: true,
              deadline: DateTime.now().add(left),
            ),
          );
        }),
      );
      await tester.tap(find.text('open'));
      await tester.pump();
    }

    testWidgets('bấm Đã kết nối được trả về true', (tester) async {
      await open(tester, const Duration(minutes: 3));
      expect(
        find.textContaining('tên "NhaMoi" và mật khẩu mới'),
        findsOneWidget,
      );

      await tester.tap(find.text('Đã kết nối được'));
      await tester.pumpAndSettle();
      expect(result, isTrue);
    });

    testWidgets('hết giờ tự đóng và trả về false', (tester) async {
      await open(tester, const Duration(seconds: 2));
      // Đồng hồ tính theo giờ thật, nên chờ thật 3 giây rồi cho Timer chạy.
      await tester.runAsync(
        () => Future<void>.delayed(const Duration(seconds: 3)),
      );
      await tester.pump(const Duration(seconds: 1));
      await tester.pumpAndSettle();

      expect(result, isFalse);
    });
  });
}
