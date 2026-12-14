import 'dart:async';

import 'package:flutter/material.dart';

import '../net/tool_host.dart';

/// Hộp thoại chờ người dùng kết nối lại bằng Wi-Fi mới.
///
/// Trả true khi người dùng bấm "Đã kết nối được"; false khi bấm "Không kết
/// nối được" hoặc hết giờ. Hết giờ mà chưa xác nhận thì router tự rollback.
Future<bool> showWifiRejoinDialog(
  BuildContext context,
  WifiRejoinRequest request,
) async =>
    await showDialog<bool>(
      context: context,
      barrierDismissible: false,
      builder: (_) => _WifiRejoinDialog(request: request),
    ) ??
    false;

class _WifiRejoinDialog extends StatefulWidget {
  const _WifiRejoinDialog({required this.request});

  final WifiRejoinRequest request;

  @override
  State<_WifiRejoinDialog> createState() => _WifiRejoinDialogState();
}

class _WifiRejoinDialogState extends State<_WifiRejoinDialog> {
  late Duration _left;
  Timer? _timer;

  @override
  void initState() {
    super.initState();
    _left = _remaining();
    // Mỗi giây vẽ lại một lần; hết giờ thì tự đóng với kết quả false.
    _timer = Timer.periodic(const Duration(seconds: 1), (_) {
      final left = _remaining();
      if (left == Duration.zero) {
        _timer?.cancel();
        if (mounted) Navigator.of(context).pop(false);
        return;
      }
      setState(() => _left = left);
    });
  }

  Duration _remaining() {
    final left = widget.request.deadline.difference(DateTime.now());
    return left.isNegative ? Duration.zero : left;
  }

  @override
  void dispose() {
    _timer?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final request = widget.request;
    final minutes = _left.inMinutes;
    final seconds = (_left.inSeconds % 60).toString().padLeft(2, '0');
    final ssid = request.newSsid;
    final what = [
      if (ssid != null) 'tên "$ssid"',
      if (request.passwordChanged) 'mật khẩu mới',
    ].join(' và ');

    return AlertDialog(
      icon: const Icon(Icons.wifi_find_rounded),
      title: const Text('Kết nối lại Wi-Fi', textAlign: TextAlign.center),
      content: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          Text(
            'Router ${request.deviceAlias} đã áp dụng Wi-Fi mới. Hãy kết nối '
            'một thiết bị vào Wi-Fi bằng $what, rồi xác nhận bên dưới.',
            textAlign: TextAlign.center,
          ),
          const SizedBox(height: 16),
          Text(
            '$minutes:$seconds',
            style: Theme.of(context).textTheme.headlineMedium,
          ),
          const Text(
            'Hết giờ mà chưa xác nhận, router tự khôi phục Wi-Fi cũ.',
            textAlign: TextAlign.center,
          ),
        ],
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.of(context).pop(false),
          child: const Text('Không kết nối được'),
        ),
        FilledButton(
          onPressed: () => Navigator.of(context).pop(true),
          child: const Text('Đã kết nối được'),
        ),
      ],
    );
  }
}
