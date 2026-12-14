import 'package:chatbot/llm/chat_controller.dart';
import 'package:chatbot/llm/net_tools.dart';
import 'package:chatbot/net/tool_host.dart';
import 'package:flutter_test/flutter_test.dart';

import 'tool_catalogue.dart';

void main() {
  group('parseWifiChangeCommand', () {
    String? read(String prompt) {
      final command = parseWifiChangeCommand(prompt);
      return command == null
          ? null
          : '${command.ssid}|${command.changePassword}';
    }

    test('bắt câu đổi Wi-Fi, có dấu và không dấu', () {
      expect(read('Đổi tên wifi thành Oneai33'), 'Oneai33|false');
      expect(read('doi ten wifi thanh NhaMoi va mat khau'), 'NhaMoi|true');
      expect(read('Thay đổi SSID mới là "Cafe_5G"'), 'Cafe_5G|false');
      expect(read('đổi Tên Wifi Thành ABC'), 'ABC|false');
      expect(read('đổi wifi'), 'null|false');
    });

    test('không bao giờ lấy mật khẩu gõ trong chat', () {
      final command = parseWifiChangeCommand(
        'Đổi mật khẩu wifi thành abc12345',
      );

      expect(command!.ssid, isNull);
      expect(command.changePassword, isTrue);
      expect(command.toToolArguments().toString(), isNot(contains('abc12345')));
    });

    test('câu hỏi đọc và câu đổi LAN không bị bắt', () {
      expect(read('Tên wifi là gì?'), isNull);
      expect(read('wifi hiện tại tên gì'), isNull);
      expect(
        read('Đổi IP LAN thành 192.168.2.1, netmask 255.255.255.0'),
        isNull,
      );
    });
  });

  group('wifiChangeCompletionText', () {
    test('dùng message app viết', () {
      expect(
        wifiChangeCompletionText(
          '{"status":"cancelled","message":"Đã hủy."}',
          failed: false,
        ),
        'Đã hủy.',
      );
    });

    test('lỗi router và lỗi không rõ', () {
      expect(
        wifiChangeCompletionText('{"error":"tool_failed"}', failed: false),
        contains('tool_failed'),
      );
      expect(
        wifiChangeCompletionText('{"error":"x"}', failed: true),
        startsWith('Không xác minh'),
      );
      expect(
        wifiChangeCompletionText('không phải json', failed: false),
        startsWith('Không xác minh'),
      );
    });
  });

  group('wifi_set_preview chỉ đưa cho model khi router làm trọn được', () {
    test('có đủ 3 tool Wi-Fi', () {
      expect(llmRouterToolsFor(kWifiSetToolNames), {'wifi_set_preview'});
      expect(
        namesOf(toolsFor(realCatalogue(), kWifiSetToolNames)),
        contains('wifi_set_preview'),
      );
    });

    test('thiếu apply hoặc health_confirm', () {
      for (final missing in ['wifi_set_apply', 'wifi_set_health_confirm']) {
        final device = {...kWifiSetToolNames}..remove(missing);
        expect(llmRouterToolsFor(device), isEmpty, reason: missing);
      }
    });

    test('model không có tham số mật khẩu, không thấy apply', () {
      final tool = realCatalogue().singleWhere(
        (t) => t.name == 'wifi_set_preview',
      );

      expect(tool.parameters.map((p) => p.name), ['ssid', 'change_password']);
      expect(namesOf(realCatalogue()), isNot(contains('wifi_set_apply')));
      expect(kSystemPrompt, contains('wifi_set_preview'));
      expect(kSystemPrompt, isNot(contains('wifi_set_apply')));
    });

    test('model đọc được cả hai băng', () {
      expect(kWifiSections, containsAll(['ra0', 'rax0']));
    });
  });
}
