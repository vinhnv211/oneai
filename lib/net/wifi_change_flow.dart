import 'agent_protocol.dart';
import 'validation.dart';

/// Target app luôn gửi: đổi cả hai băng (`rax0` 2.4 GHz và `ra0` 5 GHz) trong
/// một giao dịch, để người dùng chỉ thấy một tên Wi-Fi.
const String kWifiChangeTarget = 'all';

/// Các section wireless mà target [kWifiChangeTarget] bao gồm trên board.
const List<String> kWifiChangeSections = ['rax0', 'ra0'];

/// Thời gian dự phòng trừ khỏi hạn xác nhận của router, để lời gọi
/// health_confirm không đến sát nút lúc guard bắt đầu rollback.
const Duration kWifiDeadlineMargin = Duration(seconds: 5);

/// Thứ người dùng nhập trong hộp thoại. Chỉ app giữ, không bao giờ đến model.
class WifiChangeInput {
  const WifiChangeInput({this.ssid, this.password});

  /// SSID mới, hoặc null nếu giữ nguyên.
  final String? ssid;

  /// Mật khẩu mới, hoặc null nếu giữ nguyên.
  final String? password;

  /// Không bao giờ in mật khẩu, kể cả khi bị log nhầm.
  @override
  String toString() =>
      'WifiChangeInput(ssid: $ssid, password: '
      '${password == null ? 'null' : '***'})';
}

/// Kết quả một lượt đổi Wi-Fi, ở dạng model đọc được. Không có token, không có
/// mật khẩu.
class WifiChangeOutcome {
  const WifiChangeOutcome({
    required this.status,
    required this.message,
    this.ssid,
    this.passwordChanged = false,
  });

  final String status;
  final String message;

  /// SSID mới khi đã đổi tên (để model và chat hiển thị). Không phải bí mật.
  final String? ssid;
  final bool passwordChanged;

  Map<String, Object?> toModelJson() => {
    'status': status,
    'message': message,
    'ssid': ?ssid,
    'password_changed': passwordChanged,
  };
}

/// Gọi `wifi_set_preview` hoặc `wifi_set_apply` trên agent.
typedef CallWifiTool =
    Future<Map<String, dynamic>> Function(Map<String, dynamic> arguments);

/// Gọi `wifi_set_apply`. Trả null khi mất phản hồi (thiết bị dùng Wi-Fi của
/// router bị rớt lúc reload), lúc đó không biết apply đã chạy hay chưa.
typedef ApplyWifiPlan =
    Future<Map<String, dynamic>?> Function(Map<String, dynamic> arguments);

/// Chờ người dùng xác nhận đã kết nối lại được bằng Wi-Fi mới. Trả false nếu
/// người dùng báo không được hoặc hết giờ.
typedef AwaitWifiRejoin =
    Future<bool> Function({required String? newSsid, required DateTime deadline});

/// Kết nối lại agent, kiểm tra router phát đúng [expectedSsid] (nếu có), rồi
/// gọi `wifi_set_health_confirm`. Trả true chỉ khi router báo `confirmed`.
typedef ConfirmWifiHealth =
    Future<bool> Function({
      required String healthToken,
      required String? expectedSsid,
      required DateTime deadline,
    });

final RegExp _token = RegExp(r'^[0-9a-f]{64}$');

/// Quy tắc của một lượt đổi Wi-Fi đã được người dùng duyệt.
///
/// Không phụ thuộc SSH, UI hay LLM: bên gọi truyền các thao tác vào, để test
/// kiểm trực tiếp những quy tắc chặn áp dụng ngoài ý muốn.
///
/// [input] null nghĩa là người dùng đã hủy hộp thoại. Hộp thoại nhập cũng
/// chính là bước xác nhận, nên preview và apply chạy liền nhau sau đó.
Future<WifiChangeOutcome> runApprovedWifiChange({
  required bool applyEnabled,
  required WifiChangeInput? input,
  required CallWifiTool preview,
  required ApplyWifiPlan apply,
  required AwaitWifiRejoin awaitRejoin,
  required ConfirmWifiHealth confirmHealth,
  DateTime Function() now = DateTime.now,
}) async {
  if (input == null) {
    return const WifiChangeOutcome(
      status: 'cancelled',
      message: 'Người dùng đã hủy, Wi-Fi không thay đổi.',
    );
  }
  if (!applyEnabled) {
    return const WifiChangeOutcome(
      status: 'apply_disabled',
      message: 'Đổi Wi-Fi chưa được bật trong ứng dụng.',
    );
  }

  final ssid = input.ssid;
  final password = input.password;
  final problem = (ssid == null && password == null)
      ? 'Cần đổi tên Wi-Fi, mật khẩu, hoặc cả hai.'
      : (ssid != null ? wifiSsidProblem(ssid) : null) ??
            (password != null ? wifiPasswordProblem(password) : null);
  if (problem != null) {
    return WifiChangeOutcome(status: 'invalid_input', message: problem);
  }
  final passwordChanged = password != null;

  final Map<String, dynamic> plan;
  try {
    plan = await preview({
      'target': kWifiChangeTarget,
      'ssid': ?ssid,
      'password': ?password,
    });
  } on AgentErrorException catch (error) {
    return WifiChangeOutcome(
      status: error.code == 'no_change' ? 'no_change' : 'preview_failed',
      message: error.code == 'no_change'
          ? 'Wi-Fi đã dùng đúng tên này; router không thay đổi.'
          : 'Router từ chối tạo bản xem trước (${error.code}); Wi-Fi không '
                'thay đổi.',
    );
  }

  final planToken = plan['plan_token'];
  final healthToken = plan['health_token'];
  final window = plan['health_window_seconds'];
  if (planToken is! String ||
      !_token.hasMatch(planToken) ||
      healthToken is! String ||
      !_token.hasMatch(healthToken) ||
      window is! num ||
      window <= kWifiDeadlineMargin.inSeconds) {
    throw AgentProtocolException('Preview Wi-Fi không trả về mã hợp lệ.');
  }

  // Tính hạn theo đồng hồ của máy này, lấy mốc *trước* khi gửi apply: router
  // tính hạn từ lúc nó nhận apply, nên mốc này luôn sớm hơn hoặc bằng. Không
  // dựa vào `deadline` router trả về vì đồng hồ board có thể lệch, và phản hồi
  // apply có thể không bao giờ về.
  final deadline = now()
      .add(Duration(seconds: window.toInt()))
      .subtract(kWifiDeadlineMargin);

  final Map<String, dynamic>? applied;
  try {
    applied = await apply({'plan_token': planToken, 'confirmed': true});
  } on AgentErrorException catch (error) {
    // Agent trả lỗi trước khi bật guard (cấu hình chưa đổi) hoặc sau khi đã
    // tự rollback. Cả hai trường hợp Wi-Fi đều đang ở cấu hình cũ.
    return WifiChangeOutcome(
      status: 'apply_failed',
      message:
          'Router không áp dụng được thay đổi (${error.code}); Wi-Fi vẫn giữ '
          'hoặc đã được khôi phục về cấu hình cũ.',
    );
  }
  if (applied != null && applied['status'] != 'pending_health_confirmation') {
    return const WifiChangeOutcome(
      status: 'apply_failed',
      message: 'Router trả về trạng thái không mong đợi sau khi áp dụng.',
    );
  }

  final rejoined = await awaitRejoin(newSsid: ssid, deadline: deadline);
  if (!rejoined) {
    return WifiChangeOutcome(
      status: 'rollback_pending',
      message:
          'Không xác nhận được kết nối bằng Wi-Fi mới. Router sẽ tự khôi phục '
          'tên và mật khẩu cũ khi hết hạn chờ.',
      ssid: ssid,
      passwordChanged: passwordChanged,
    );
  }

  final healthy = await confirmHealth(
    healthToken: healthToken,
    expectedSsid: ssid,
    deadline: deadline,
  );
  return healthy
      ? WifiChangeOutcome(
          status: 'confirmed',
          message: 'Đã đổi Wi-Fi trên cả hai băng tần và xác nhận hoạt động.',
          ssid: ssid,
          passwordChanged: passwordChanged,
        )
      : WifiChangeOutcome(
          status: 'health_confirmation_failed',
          message:
              'Không kết nối lại được router để xác nhận trước hạn. Router sẽ '
              'tự khôi phục Wi-Fi cũ.',
          ssid: ssid,
          passwordChanged: passwordChanged,
        );
}
