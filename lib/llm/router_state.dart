import '../net/device_profile.dart';
import '../net/tool_host.dart';

/// Dựng phần ngữ cảnh router nhỏ, không chứa bí mật, đặt cuối system prompt.
///
/// Cố ý chỉ có bí danh và cờ cài đặt: không có host, tài khoản, mật khẩu,
/// token xác nhận hay kết quả tool. Cũng không có gì đổi khi kết nối/ngắt
/// (thiết bị đang nối, danh sách tool): system prompt phải giữ nguyên để
/// engine dùng lại KV cache. Model biết đã kết nối qua kết quả connect_device
/// trong lịch sử, hoặc qua lỗi "Hãy gọi connect_device trước".
Future<Map<String, Object?>> buildRouterState({
  required DeviceStore deviceStore,
  required ToolHost toolHost,
}) async {
  final aliases = (await deviceStore.list())
      .map((device) => device.alias)
      .toList(growable: false);
  return routerStateFor(
    aliases: aliases,
    networkApplyEnabled: toolHost.networkApplyEnabled,
  );
}

/// Dạng thuần cho test; bên gọi chỉ truyền bí danh, không truyền hồ sơ.
Map<String, Object?> routerStateFor({
  required List<String> aliases,
  required bool networkApplyEnabled,
}) => {
  'saved_device_aliases': aliases,
  'network_apply_enabled': networkApplyEnabled,
};
