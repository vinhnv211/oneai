import 'package:chatbot/llm/chat_controller.dart';
import 'package:chatbot/llm/llm_service.dart';
import 'package:chatbot/llm/net_tools.dart';
import 'package:chatbot/llm/router_state.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:llamadart/llamadart.dart';

import 'tool_catalogue.dart';

/// Các sửa để model 3B trên CPU trả lời nhanh và gọi đúng tool:
/// - phần đầu prompt cố định giữa các lượt để engine dùng lại KV cache;
/// - model hứa "Đang lấy…" mà không gọi tool thì vòng đầu chạy lại, bắt buộc
///   gọi tool;
/// - tham số ngoài danh sách hợp lệ về giá trị mặc định (grammar không ép enum).
void main() {
  group('systemPromptFor', () {
    final prompt = systemPromptFor(
      routerStateFor(aliases: const ['vnpt'], networkApplyEnabled: false),
    );

    test('quy tắc cố định đứng đầu, trạng thái router nối sau', () {
      expect(prompt, startsWith(kSystemPrompt));
      expect(prompt, contains('"saved_device_aliases":["vnpt"]'));
    });

    test('không chứa gì đổi khi kết nối, nên giữ được KV cache', () {
      expect(prompt, isNot(contains('connected_device_alias')));
      expect(prompt, isNot(contains('available_router_tools')));
    });
  });

  group('promptToolNames', () {
    List<String> offered({
      required bool connected,
      Set<String> device = const {},
    }) => toolsFor(
      realCatalogue(),
      promptToolNames(isConnected: connected, deviceToolNames: device),
    ).map((tool) => tool.name).toList();

    test(
      'thiết bị đủ chức năng: danh sách tool trước và sau kết nối giống hệt',
      () {
        expect(
          offered(connected: true, device: kAssumedAgentToolNames),
          offered(connected: false),
        );
      },
    );

    test('chưa kết nối vẫn đưa tool router, kể cả đổi Wi-Fi', () {
      expect(
        offered(connected: false),
        containsAll(['connect_device', 'wifi_get', 'wifi_set_preview']),
      );
    });

    test('đã kết nối thì vẫn lọc theo thiết bị như trước', () {
      expect(offered(connected: true, device: const {'wifi_get'}), [
        'list_devices',
        'connect_device',
        'wifi_get',
      ]);
    });
  });

  group('isPromiseWithoutAction', () {
    test('bắt các câu hứa suông đã gặp và biến thể', () {
      for (final text in [
        'Đang lấy tên Wi-Fi.',
        'Đang lấy IP LAN.',
        'đang kiểm tra router',
        'Để tôi xem cấu hình.',
        'Tôi sẽ lấy thông tin ngay.',
        'Vui lòng chờ trong giây lát.',
      ]) {
        expect(isPromiseWithoutAction(text), isTrue, reason: text);
      }
    });

    test('không bắt câu trả lời thật', () {
      for (final text in [
        'Tên Wi-Fi hiện tại là 0neai.',
        'IP LAN hiện tại là 192.168.10.1.',
        'Đã kết nối thành công đến router vnpt.',
        '',
      ]) {
        expect(isPromiseWithoutAction(text), isFalse, reason: text);
      }
    });

    test('không bắt câu dài tình cờ mở đầu bằng "Đang"', () {
      expect(isPromiseWithoutAction('Đang dùng ${'x' * 200}'), isFalse);
    });
  });

  group('planToolRound với forceToolCall', () {
    final offered = toolsFor(realCatalogue(), kAssumedAgentToolNames);

    test('giữ nguyên danh sách tool, bắt buộc gọi', () {
      final plan = planToolRound(
        offered: offered,
        requiredToolName: null,
        requiredToolHasBeenCalled: false,
        forceToolCall: true,
      );

      expect(plan.tools, offered);
      expect(plan.toolChoice, ToolChoice.required);
    });

    test('vòng cuối không đưa tool thì không ép', () {
      final plan = planToolRound(
        offered: null,
        requiredToolName: null,
        requiredToolHasBeenCalled: false,
        forceToolCall: true,
      );

      expect(plan.toolChoice, ToolChoice.none);
    });
  });

  group('resolveToolArgument', () {
    String wifi(String? written) => resolveToolArgument(
      written,
      choices: kWifiSections,
      defaultValue: kDefaultWifiSection,
    );

    test('giá trị hợp lệ giữ nguyên', () {
      expect(wifi('ra0'), 'ra0');
      expect(wifi(' rax0 '), 'rax0');
    });

    test('bỏ trống hoặc ngoài danh sách thì về mặc định', () {
      expect(wifi(null), kDefaultWifiSection);
      expect(wifi(''), kDefaultWifiSection);
      expect(wifi('lan'), kDefaultWifiSection);
      expect(wifi('wlan0'), kDefaultWifiSection);
    });

    test('tool không có danh sách thì nhận mọi giá trị', () {
      expect(
        resolveToolArgument('eth0', defaultValue: kDefaultTrafficInterface),
        'eth0',
      );
    });
  });

  test('quy tắc 3 và 10 của system prompt', () {
    expect(kSystemPrompt, contains('“đang lấy”'));
    expect(kSystemPrompt, contains('Ở các lượt sau'));
  });
}
