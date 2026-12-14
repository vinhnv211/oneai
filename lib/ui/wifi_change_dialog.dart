import 'package:flutter/material.dart';

import '../net/tool_host.dart';
import '../net/validation.dart';
import '../net/wifi_change_flow.dart';

/// Nhãn băng tần cho từng section, chỉ để hiển thị.
const Map<String, String> _bandLabels = {'rax0': '2.4 GHz', 'ra0': '5 GHz'};

/// Hộp thoại nhập tên/mật khẩu Wi-Fi mới, đồng thời là bước xác nhận.
///
/// Trả về [WifiChangeInput] khi người dùng bấm Áp dụng, null khi hủy. Mật khẩu
/// chỉ sống trong hộp thoại này và trong giá trị trả về, không đi qua chat.
Future<WifiChangeInput?> showWifiChangeDialog(
  BuildContext context,
  WifiChangeRequest request,
) => showDialog<WifiChangeInput>(
  context: context,
  barrierDismissible: false,
  builder: (_) => _WifiChangeDialog(request: request),
);

class _WifiChangeDialog extends StatefulWidget {
  const _WifiChangeDialog({required this.request});

  final WifiChangeRequest request;

  @override
  State<_WifiChangeDialog> createState() => _WifiChangeDialogState();
}

class _WifiChangeDialogState extends State<_WifiChangeDialog> {
  late final TextEditingController _ssid;
  final _password = TextEditingController();
  final _repeat = TextEditingController();
  late bool _changePassword;
  bool _showPassword = false;

  @override
  void initState() {
    super.initState();
    final current = widget.request.currentSsids.values.toSet();
    // Điền sẵn: tên người dùng nói trong chat, nếu không thì tên đang dùng
    // (khi hai băng cùng tên), nếu không thì để trống cho người dùng chọn.
    _ssid = TextEditingController(
      text:
          widget.request.suggestedSsid ??
          (current.length == 1 ? current.first : ''),
    );
    _changePassword = widget.request.passwordRequested;
  }

  @override
  void dispose() {
    _ssid.dispose();
    _password.dispose();
    _repeat.dispose();
    super.dispose();
  }

  /// SSID gửi đi: null nếu mọi băng đã dùng đúng tên này (không đổi tên).
  String? get _newSsid {
    final value = _ssid.text;
    final unchanged = widget.request.currentSsids.values.every(
      (ssid) => ssid == value,
    );
    return unchanged ? null : value;
  }

  String? get _ssidError => wifiSsidProblem(_ssid.text);

  String? get _passwordError =>
      _changePassword ? wifiPasswordProblem(_password.text) : null;

  String? get _repeatError => _changePassword && _repeat.text != _password.text
      ? 'Hai lần nhập mật khẩu không khớp.'
      : null;

  bool get _canApply =>
      _ssidError == null &&
      _passwordError == null &&
      _repeatError == null &&
      (_newSsid != null || _changePassword);

  void _apply() {
    if (!_canApply) return;
    Navigator.of(context).pop(
      WifiChangeInput(
        ssid: _newSsid,
        password: _changePassword ? _password.text : null,
      ),
    );
  }

  @override
  Widget build(BuildContext context) {
    final scheme = Theme.of(context).colorScheme;
    final text = Theme.of(context).textTheme;
    final current = widget.request.currentSsids;

    return AlertDialog(
      icon: const Icon(Icons.wifi_password_rounded),
      title: Text(
        'Đổi Wi-Fi trên ${widget.request.deviceAlias}',
        textAlign: TextAlign.center,
      ),
      content: SingleChildScrollView(
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          mainAxisSize: MainAxisSize.min,
          children: [
            Text('Đang dùng', style: text.labelSmall),
            const SizedBox(height: 4),
            for (final entry in current.entries)
              Text(
                '${_bandLabels[entry.key] ?? entry.key}: ${entry.value}',
                style: text.bodyMedium,
              ),
            const SizedBox(height: 16),
            TextField(
              controller: _ssid,
              maxLength: 32,
              autocorrect: false,
              decoration: InputDecoration(
                labelText: 'Tên Wi-Fi mới (cả hai băng)',
                errorText: _ssid.text.isEmpty ? null : _ssidError,
              ),
              onChanged: (_) => setState(() {}),
            ),
            SwitchListTile(
              contentPadding: EdgeInsets.zero,
              title: const Text('Đổi mật khẩu'),
              value: _changePassword,
              onChanged: (value) => setState(() => _changePassword = value),
            ),
            if (_changePassword) ...[
              _passwordField(
                controller: _password,
                label: 'Mật khẩu mới',
                error: _password.text.isEmpty ? null : _passwordError,
                toggle: true,
              ),
              const SizedBox(height: 8),
              _passwordField(
                controller: _repeat,
                label: 'Nhập lại mật khẩu',
                error: _repeat.text.isEmpty ? null : _repeatError,
              ),
            ],
            const SizedBox(height: 16),
            Container(
              padding: const EdgeInsets.all(12),
              decoration: BoxDecoration(
                color: scheme.errorContainer,
                borderRadius: BorderRadius.circular(12),
              ),
              child: Text(
                'Mọi thiết bị đang dùng Wi-Fi của router sẽ mất kết nối khoảng '
                '25 giây. Sau đó bạn có 3 phút để kết nối lại bằng Wi-Fi mới; '
                'nếu không xác nhận được, router tự khôi phục Wi-Fi cũ.',
                style: text.bodySmall?.copyWith(color: scheme.onErrorContainer),
              ),
            ),
          ],
        ),
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.of(context).pop(),
          child: const Text('Hủy'),
        ),
        FilledButton(
          onPressed: _canApply ? _apply : null,
          child: const Text('Áp dụng'),
        ),
      ],
    );
  }

  Widget _passwordField({
    required TextEditingController controller,
    required String label,
    required String? error,
    bool toggle = false,
  }) => TextField(
    controller: controller,
    obscureText: !_showPassword,
    maxLength: 63,
    autocorrect: false,
    enableSuggestions: false,
    keyboardType: TextInputType.visiblePassword,
    decoration: InputDecoration(
      labelText: label,
      errorText: error,
      counterText: '',
      suffixIcon: toggle
          ? IconButton(
              tooltip: _showPassword ? 'Ẩn mật khẩu' : 'Hiện mật khẩu',
              icon: Icon(
                _showPassword ? Icons.visibility_off : Icons.visibility,
              ),
              onPressed: () => setState(() => _showPassword = !_showPassword),
            )
          : null,
    ),
    onChanged: (_) => setState(() {}),
  );
}
