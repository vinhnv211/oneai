import 'dart:async';

import 'package:dartssh2/dartssh2.dart';
import 'package:flutter/foundation.dart';

import 'agent_protocol.dart';
import 'device_profile.dart';
import 'mcp_client.dart';
import 'mcp_transport.dart';
import 'network_apply_flow.dart';
import 'openwrt_session.dart';
import 'wifi_change_flow.dart';

/// Nội dung người dùng được hỏi để duyệt.
class ConfirmRequest {
  const ConfirmRequest({
    required this.deviceAlias,
    required this.summary,
    required this.pendingChanges,
    this.warning,
  });

  final String deviceAlias;

  /// Một dòng mô tả ý định, ví dụ "Đổi địa chỉ IP LAN thành 192.168.2.1".
  final String summary;

  /// Thay đổi đã staging, mỗi field một dòng `trước → sau`. Giá trị lấy từ
  /// diff agent báo về cho kế hoạch này nên hộp thoại không lệch khỏi thứ sẽ
  /// thật sự được ghi; chỉ nhãn field là của app.
  final String pendingChanges;

  /// Chỉ đặt cho thay đổi có thể làm mất kết nối tới thiết bị.
  final String? warning;
}

typedef ConfirmCallback = Future<bool> Function(ConfirmRequest request);

/// Ba tool agent cần có để app đổi Wi-Fi trọn vẹn. Thiếu một là không đưa
/// `wifi_set_preview` cho model, vì app không tự áp dụng và xác nhận được.
const Set<String> kWifiSetToolNames = {
  'wifi_set_preview',
  'wifi_set_apply',
  'wifi_set_health_confirm',
};

/// Nội dung hộp thoại nhập Wi-Fi mới. Hộp thoại này đồng thời là bước xác
/// nhận: bấm Áp dụng là đồng ý đổi.
class WifiChangeRequest {
  const WifiChangeRequest({
    required this.deviceAlias,
    required this.currentSsids,
    this.suggestedSsid,
    this.passwordRequested = false,
  });

  final String deviceAlias;

  /// SSID hiện tại theo section (`rax0`, `ra0`), đọc từ router ngay trước khi
  /// mở hộp thoại.
  final Map<String, String> currentSsids;

  /// Tên người dùng nói trong chat, chỉ để điền sẵn; người dùng vẫn sửa được.
  final String? suggestedSsid;

  /// Người dùng có nhắc tới mật khẩu hay không, để mở sẵn ô mật khẩu.
  final bool passwordRequested;
}

/// Trả null khi người dùng hủy.
typedef WifiChangeCallback =
    Future<WifiChangeInput?> Function(WifiChangeRequest request);

/// Nội dung hộp thoại chờ kết nối lại sau khi router đã áp dụng Wi-Fi mới.
class WifiRejoinRequest {
  const WifiRejoinRequest({
    required this.deviceAlias,
    required this.newSsid,
    required this.passwordChanged,
    required this.deadline,
  });

  final String deviceAlias;

  /// Null khi chỉ đổi mật khẩu.
  final String? newSsid;
  final bool passwordChanged;

  /// Sau thời điểm này router tự khôi phục Wi-Fi cũ.
  final DateTime deadline;
}

/// Trả true khi người dùng xác nhận đã kết nối được bằng Wi-Fi mới.
typedef WifiRejoinCallback = Future<bool> Function(WifiRejoinRequest request);

/// Nội dung hộp thoại chờ điện thoại nhận địa chỉ mới sau khi đổi IP LAN.
class LanRejoinRequest {
  const LanRejoinRequest({
    required this.deviceAlias,
    required this.newHost,
    required this.deadline,
    required this.result,
  });

  final String deviceAlias;

  /// IP LAN mới của router.
  final String newHost;

  /// Sau thời điểm này router tự khôi phục IP cũ.
  final DateTime deadline;

  /// Kết quả vòng kết nối lại và xác nhận đang chạy nền: true khi router đã
  /// xác nhận ở địa chỉ mới. Hộp thoại đóng khi future này xong.
  final Future<bool> result;
}

/// Trả false khi người dùng chọn dừng chờ; true khi muốn chờ tới khi
/// [LanRejoinRequest.result] xong. Không tự chốt gì: chỉ vòng kết nối lại
/// mới gửi xác nhận cho router.
typedef LanRejoinCallback = Future<bool> Function(LanRejoinRequest request);

/// Chuỗi lỗi an toàn để ghi log: chỉ loại lỗi và mã/thông điệp ngắn, không
/// bao giờ có token hay mật khẩu (các ngoại lệ này không mang chúng).
String _reconnectErrorForLog(Object error) {
  final text = switch (error) {
    AgentErrorException(:final code) => 'agent $code',
    OpenWrtException(:final message) => message,
    TimeoutException() => 'timeout',
    _ => error.runtimeType.toString(),
  };
  return text.length > 120 ? text.substring(0, 120) : text;
}

/// Trạng thái dùng chung, có thể thay đổi, mà các tool mạng thao tác lên.
///
/// Giữ kết nối SSH, client agent chạy trên đó, và callback hỏi người dùng
/// duyệt thay đổi. Catalogue tool dựng một lần lúc khởi động, nhưng hai thứ
/// thì không: callback xác nhận thuộc về màn hình đang ở trên cùng, và danh
/// sách tool đáng đưa ra phụ thuộc thiết bị đang kết nối.
class ToolHost {
  /// Cố ý không phải thiết lập do model điều khiển. App chỉ bật khi tự lo được
  /// trọn vẹn apply, kết nối lại và xác nhận sức khoẻ.
  ToolHost({this.networkApplyEnabled = false});

  OpenWrtSession? _session;
  McpClient? _client;
  String? _alias;

  /// Do màn hình chat gán; mặc định là từ chối, để không lệnh ghi nào lọt qua
  /// khi không có UI nào đang lắng nghe.
  ConfirmCallback confirm = (_) async => false;

  /// Do màn hình chat gán. Mặc định là hủy, để không đổi Wi-Fi khi không có
  /// hộp thoại nào hiện ra.
  WifiChangeCallback askWifiChange = (_) async => null;

  /// Do màn hình chat gán. Mặc định là "không kết nối được": không bao giờ tự
  /// chốt thay đổi Wi-Fi khi không có ai xác nhận.
  WifiRejoinCallback awaitWifiRejoin = (_) async => false;

  /// Do màn hình chat gán để hiện hướng dẫn kết nối lại. Mặc định chỉ chờ
  /// vòng kết nối lại: việc xác nhận vẫn đòi router trả lời ở địa chỉ mới,
  /// nên không có UI cũng không chốt nhầm.
  LanRejoinCallback awaitLanRejoin = (_) async => true;

  final bool networkApplyEnabled;

  bool _networkChangeInProgress = false;
  bool get networkChangeInProgress => _networkChangeInProgress;

  McpClient? get client => _client;

  /// Hiện có phiên agent nào đang sống hay không.
  bool get isConnected => _client != null && !(_session?.isClosed ?? true);

  /// Tên các tool thiết bị đang kết nối tự khai. Rỗng khi chưa kết nối.
  ///
  /// Đây là thứ thu hẹp prompt về những tool thật sự chạy được. Cố ý dùng cùng
  /// phép kiểm tra liveness với [requireClient]: sau khi phiên SSH rớt, danh
  /// sách của thiết bị cũ không được giữ lại tool nay chỉ có thể lỗi.
  ///
  /// Chỉ tên, không bao giờ có mô tả — cùng ranh giới tin cậy với
  /// [McpServerInfo].
  Set<String> get deviceToolNames => isConnected
      ? _client!.server?.toolNames ?? const <String>{}
      : const <String>{};

  /// Bí danh thiết bị đang kết nối, dùng cho hộp thoại xác nhận.
  String get deviceAlias => _alias ?? 'thiết bị';

  String? get connectedDeviceAlias => isConnected ? _alias : null;

  /// Agent đang kết nối, hoặc lỗi chỉ cho model biết phải làm gì trước.
  McpClient requireClient() {
    if (_networkChangeInProgress) {
      throw OpenWrtException(
        'Đang đổi cấu hình mạng; chờ kết nối lại và xác nhận an toàn xong.',
      );
    }
    final client = _client;
    if (client == null || !isConnected) {
      throw OpenWrtException(
        'Chưa kết nối tới thiết bị nào. Hãy gọi connect_device trước.',
      );
    }
    return client;
  }

  /// Do net_tools gán: thử tự kết nối khi chưa có phiên. Null thì không tự
  /// kết nối. Không làm gì (không ném) khi không biết chọn router nào.
  Future<void> Function()? autoConnect;

  /// Như [requireClient], nhưng chưa kết nối thì tự kết nối một lần trước.
  ///
  /// Lỗi SSH/agent của lần tự kết nối được ném thẳng để model nói đúng nguyên
  /// nhân. Không tự kết nối được (ví dụ nhiều router) thì trả lỗi của
  /// [requireClient]. Không chạy khi đang đổi mạng: luồng đó tự kết nối lại.
  /// Không cần chống gọi trùng: tool của model chạy lần lượt.
  Future<McpClient> ensureClient() async {
    final connect = autoConnect;
    if (!_networkChangeInProgress && !isConnected && connect != null) {
      await connect();
    }
    return requireClient();
  }

  Future<void> adopt(OpenWrtSession session, McpClient client) async {
    await _session?.close();
    _session = session;
    _client = client;
    _alias = session.device.alias;
  }

  Future<void> disconnect() async {
    await _session?.close();
    _session = null;
    _client = null;
    _alias = null;
  }

  /// Áp dụng bản xem trước LAN tĩnh *đã được duyệt*, kết nối lại tại địa chỉ
  /// mới, rồi chốt rollback guard trên router.
  ///
  /// Cả [planToken] lẫn health token đều không rời khỏi hàm này. LLM chỉ thấy
  /// [NetworkApplyOutcome].
  Future<NetworkApplyOutcome> applyApprovedStaticLanChange({
    required DeviceStore deviceStore,
    required String planToken,
    required String healthToken,
    required DateTime deadline,
    required String newHost,
  }) async {
    if (!networkApplyEnabled) {
      return const NetworkApplyOutcome(
        status: 'apply_disabled',
        message: 'Áp dụng thay đổi mạng chưa được bật trong ứng dụng.',
      );
    }
    if (_networkChangeInProgress) {
      return const NetworkApplyOutcome(
        status: 'transaction_busy',
        message: 'Một thay đổi mạng khác đang được xử lý.',
      );
    }

    final oldSession = _session;
    final oldClient = requireClient();
    if (oldSession == null || oldSession.isClosed) {
      throw OpenWrtException('Mất kết nối trước khi có thể áp dụng thay đổi.');
    }
    final originalDevice = oldSession.device;
    final password = await deviceStore.passwordFor(originalDevice.id);
    if (password == null || password.isEmpty) {
      throw OpenWrtException('Thiết bị chưa có mật khẩu SSH được lưu.');
    }

    _networkChangeInProgress = true;
    try {
      final candidate = DeviceProfile(
        id: originalDevice.id,
        alias: originalDevice.alias,
        host: newHost,
        port: originalDevice.port,
        username: originalDevice.username,
      );
      return await runApprovedNetworkApply(
        applyEnabled: networkApplyEnabled,
        approved: true,
        proto: 'static',
        planToken: planToken,
        previewHealthToken: healthToken,
        previewDeadline: deadline,
        apply: (arguments) async {
          try {
            return await oldClient.callTool('network_set_apply', arguments);
          } on AgentProtocolException {
            // Losing this reply is expected if applying the new LAN address
            // tears down the old SSH connection. Reconnect still uses the
            // preview-bound health token and deadline above.
            return const <String, dynamic>{};
          } on SSHSocketError {
            // dartssh2 reports a connection reset as a raw socket error.
            // At this point it means the old LAN address was replaced, so
            // proceed with reconnecting to the new address.
            return const <String, dynamic>{};
          }
        },
        reconnectAndConfirmHealth: ({
          required healthToken,
          required deadline,
        }) async {
          var stopped = false;
          final loop = _reconnectAndConfirmHealth(
            deviceStore: deviceStore,
            originalDevice: originalDevice,
            password: password,
            candidate: candidate,
            healthToken: healthToken,
            deadline: deadline,
            isStopped: () => stopped,
          );
          final keepWaiting = await awaitLanRejoin(
            LanRejoinRequest(
              deviceAlias: originalDevice.alias,
              newHost: newHost,
              deadline: deadline,
              result: loop,
            ),
          );
          if (!keepWaiting) {
            debugPrint('[lan] người dùng dừng chờ kết nối lại');
            stopped = true;
          }
          // Luôn trả kết quả thật của vòng lặp: nếu router đã xác nhận ngay
          // trước khi người dùng bấm dừng thì vẫn là thành công.
          return loop;
        },
      );
    } finally {
      _networkChangeInProgress = false;
    }
  }

  Future<bool> _reconnectAndConfirmHealth({
    required DeviceStore deviceStore,
    required DeviceProfile originalDevice,
    required String password,
    required DeviceProfile candidate,
    required String healthToken,
    required DateTime deadline,
    required bool Function() isStopped,
  }) async {
    // Địa chỉ cũ dự kiến biến mất sau khi apply. Đóng nó cũng ngăn một lệnh
    // đọc sau đó tranh chấp với luồng kết nối lại và xác nhận sức khoẻ.
    await disconnect();
    final left = deadline.difference(DateTime.now()).inSeconds;
    debugPrint('[lan] chờ kết nối lại ${candidate.host}, còn $left s');

    var attempt = 0;
    String? lastError;
    while (DateTime.now().isBefore(deadline) && !isStopped()) {
      attempt++;
      OpenWrtSession? replacement;
      var confirmCalled = false;
      try {
        replacement = await OpenWrtSession.connect(
          candidate,
          password,
          timeout: const Duration(seconds: 5),
        );
        final replacementClient = McpClient(
          SshMcpTransport(replacement.client),
        );
        final server = await replacementClient.connect();
        if (!server.toolNames.contains('network_set_health_confirm')) {
          throw OpenWrtException(
            'Agent mới không hỗ trợ xác nhận sức khỏe mạng.',
          );
        }

        // Một phiên MCP sống cộng với một lần đọc LAN chứng minh địa chỉ mới
        // đúng là router này, trước khi chốt rollback guard.
        final lan = await replacementClient.callTool('network_get', {
          'interface': 'lan',
        });
        if (lan['ipaddr']?.toString() != candidate.host) {
          throw OpenWrtException(
            'Router tại địa chỉ mới không báo đúng IP LAN dự kiến.',
          );
        }
        confirmCalled = true;
        final confirmed = await replacementClient.callTool(
          'network_set_health_confirm',
          {'health_token': healthToken},
        );
        if (confirmed['status']?.toString() != 'confirmed') {
          throw OpenWrtException('Agent không xác nhận sức khỏe mạng.');
        }

        await deviceStore.upsert(
          id: originalDevice.id,
          alias: originalDevice.alias,
          host: candidate.host,
          port: originalDevice.port,
          username: originalDevice.username,
        );
        await adopt(replacement, replacementClient);
        replacement = null; // ToolHost now owns it.
        debugPrint('[lan] đã xác nhận ở ${candidate.host} (lần $attempt)');
        return true;
      } catch (error) {
        await replacement?.close();
        final reason = _reconnectErrorForLog(error);
        // Lỗi lặp lại giống hệt thì không ghi nữa, để log không bị ngập khi
        // điện thoại chưa có IP mới (mỗi giây một lần).
        if (reason != lastError) {
          debugPrint('[lan] lần $attempt tới ${candidate.host}: $reason');
          lastError = reason;
        }
        // Router đã trả lời và từ chối xác nhận (hết hạn, sai token, không
        // còn giao dịch chờ): thử lại cũng vô ích.
        if (confirmCalled && error is AgentErrorException) return false;
        if (DateTime.now().add(const Duration(seconds: 1)).isBefore(deadline)) {
          await Future<void>.delayed(const Duration(seconds: 1));
        }
      }
    }
    debugPrint(
      isStopped()
          ? '[lan] dừng sau $attempt lần'
          : '[lan] hết hạn sau $attempt lần, router sẽ tự rollback',
    );
    return false;
  }

  /// Đổi tên và/hoặc mật khẩu Wi-Fi cả hai băng tần.
  ///
  /// Đọc SSID hiện tại, mở hộp thoại để người dùng tự nhập (mật khẩu chỉ đi
  /// từ hộp thoại tới agent, không qua chat hay model), rồi preview, apply,
  /// chờ người dùng kết nối lại và chốt rollback guard.
  ///
  /// Kết quả không chứa token hay mật khẩu.
  Future<WifiChangeOutcome> changeWifi({
    required DeviceStore deviceStore,
    String? suggestedSsid,
    bool passwordRequested = false,
  }) async {
    if (!networkApplyEnabled) {
      return const WifiChangeOutcome(
        status: 'apply_disabled',
        message: 'Đổi Wi-Fi chưa được bật trong ứng dụng.',
      );
    }
    if (_networkChangeInProgress) {
      return const WifiChangeOutcome(
        status: 'transaction_busy',
        message: 'Một thay đổi mạng khác đang được xử lý.',
      );
    }

    final client = await ensureClient();
    final session = _session;
    if (session == null || session.isClosed) {
      throw OpenWrtException('Mất kết nối trước khi có thể đổi Wi-Fi.');
    }
    if (!deviceToolNames.containsAll(kWifiSetToolNames)) {
      return const WifiChangeOutcome(
        status: 'unsupported',
        message: 'Router đang kết nối không hỗ trợ đổi Wi-Fi.',
      );
    }
    final device = session.device;
    final sshPassword = await deviceStore.passwordFor(device.id);
    if (sshPassword == null || sshPassword.isEmpty) {
      throw OpenWrtException('Thiết bị chưa có mật khẩu SSH được lưu.');
    }

    final current = <String, String>{};
    for (final section in kWifiChangeSections) {
      final wifi = await client.callTool('wifi_get', {'section': section});
      current[section] = wifi['ssid']?.toString() ?? '';
    }

    final input = await askWifiChange(
      WifiChangeRequest(
        deviceAlias: deviceAlias,
        currentSsids: current,
        suggestedSsid: suggestedSsid,
        passwordRequested: passwordRequested,
      ),
    );

    _networkChangeInProgress = true;
    try {
      return await runApprovedWifiChange(
        applyEnabled: networkApplyEnabled,
        input: input,
        preview: (arguments) => client.callTool('wifi_set_preview', arguments),
        apply: (arguments) async {
          try {
            return await client.callTool('wifi_set_apply', arguments);
          } on AgentProtocolException {
            // Thiết bị đang dùng Wi-Fi của router bị rớt lúc reload, hoặc
            // phản hồi quá chậm. Không biết apply đã chạy chưa: vẫn đi tiếp
            // tới bước chờ kết nối lại; nếu không xác nhận được, guard tự
            // rollback.
            return null;
          } on SSHSocketError {
            return null;
          }
        },
        awaitRejoin: ({required newSsid, required deadline}) =>
            awaitWifiRejoin(
              WifiRejoinRequest(
                deviceAlias: deviceAlias,
                newSsid: newSsid,
                passwordChanged: input?.password != null,
                deadline: deadline,
              ),
            ),
        confirmHealth:
            ({required healthToken, required expectedSsid, required deadline}) =>
                _reconnectAndConfirmWifi(
                  device: device,
                  sshPassword: sshPassword,
                  healthToken: healthToken,
                  expectedSsid: expectedSsid,
                  deadline: deadline,
                ),
      );
    } finally {
      _networkChangeInProgress = false;
    }
  }

  /// Mở phiên mới tới đúng router (IP không đổi), kiểm tra cả hai băng đang
  /// phát SSID mới, rồi chốt rollback guard.
  Future<bool> _reconnectAndConfirmWifi({
    required DeviceProfile device,
    required String sshPassword,
    required String healthToken,
    required String? expectedSsid,
    required DateTime deadline,
  }) async {
    // Phiên cũ có thể đã chết nếu máy này dùng Wi-Fi của router. Luôn mở phiên
    // mới để chứng minh đường tới router đang thông sau khi đổi.
    await disconnect();

    while (DateTime.now().isBefore(deadline)) {
      OpenWrtSession? replacement;
      var confirmCalled = false;
      try {
        replacement = await OpenWrtSession.connect(
          device,
          sshPassword,
          timeout: const Duration(seconds: 5),
        );
        final replacementClient = McpClient(
          SshMcpTransport(replacement.client),
        );
        final server = await replacementClient.connect();
        if (!server.toolNames.contains('wifi_set_health_confirm')) {
          throw OpenWrtException('Agent không hỗ trợ xác nhận đổi Wi-Fi.');
        }
        if (expectedSsid != null) {
          for (final section in kWifiChangeSections) {
            final wifi = await replacementClient.callTool('wifi_get', {
              'section': section,
            });
            if (wifi['ssid']?.toString() != expectedSsid) {
              throw OpenWrtException('Router chưa dùng SSID mới ở $section.');
            }
          }
        }
        confirmCalled = true;
        final confirmed = await replacementClient.callTool(
          'wifi_set_health_confirm',
          {'health_token': healthToken},
        );
        if (confirmed['status']?.toString() != 'confirmed') {
          throw OpenWrtException('Agent không xác nhận đổi Wi-Fi.');
        }
        await adopt(replacement, replacementClient);
        replacement = null; // ToolHost giữ phiên này từ đây.
        return true;
      } on AgentErrorException {
        await replacement?.close();
        // Router đã trả lời và từ chối xác nhận (hết hạn, sai token, không còn
        // giao dịch chờ): thử lại cũng vô ích.
        if (confirmCalled) {
          debugPrint('[wifi] router từ chối xác nhận');
          return false;
        }
      } catch (error) {
        await replacement?.close();
        debugPrint('[wifi] chưa xác nhận được: ${_reconnectErrorForLog(error)}');
      }
      if (DateTime.now().add(const Duration(seconds: 1)).isBefore(deadline)) {
        await Future<void>.delayed(const Duration(seconds: 1));
      }
    }
    return false;
  }
}
