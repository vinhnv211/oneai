import 'dart:async';

import 'package:flutter/material.dart';

import '../net/tool_host.dart';

/// Hộp thoại chờ điện thoại nhận địa chỉ mới sau khi đổi IP LAN.
///
/// App vẫn thử kết nối lại ở nền suốt lúc hộp thoại mở; hộp thoại tự đóng
/// khi [LanRejoinRequest.result] xong (đã xác nhận, hoặc hết hạn). Trả false
/// khi người dùng bấm "Dừng chờ", true trong mọi trường hợp còn lại.
Future<bool> showLanRejoinDialog(
  BuildContext context,
  LanRejoinRequest request,
) async =>
    await showDialog<bool>(
      context: context,
      barrierDismissible: false,
      builder: (_) => _LanRejoinDialog(request: request),
    ) ??
    true;

class _LanRejoinDialog extends StatefulWidget {
  const _LanRejoinDialog({required this.request});

  final LanRejoinRequest request;

  @override
  State<_LanRejoinDialog> createState() => _LanRejoinDialogState();
}

class _LanRejoinDialogState extends State<_LanRejoinDialog> {
  late Duration _left;
  Timer? _timer;

  @override
  void initState() {
    super.initState();
    _left = _remaining();
    // Chỉ vẽ lại đồng hồ; việc kết thúc do vòng kết nối lại quyết định, để
    // hộp thoại không đóng trước khi lần thử cuối kịp xong.
    _timer = Timer.periodic(const Duration(seconds: 1), (_) {
      if (mounted) setState(() => _left = _remaining());
    });
    widget.request.result.whenComplete(() {
      if (mounted) Navigator.of(context).pop(true);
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

    return AlertDialog(
      icon: const Icon(Icons.lan_rounded),
      title: const Text('Kết nối lại router', textAlign: TextAlign.center),
      content: Column(
        mainAxisSize: MainAxisSize.min,
        children: [
          Text(
            'Router ${request.deviceAlias} đã chuyển sang ${request.newHost}. '
            'Điện thoại cần nhận địa chỉ mới: kéo thanh thông báo xuống, tắt '
            'Wi-Fi rồi bật lại (vẫn ở mạng của router). Ứng dụng tự xác nhận '
            'khi kết nối được.',
            textAlign: TextAlign.center,
          ),
          const SizedBox(height: 16),
          const SizedBox(
            width: 28,
            height: 28,
            child: CircularProgressIndicator(strokeWidth: 3),
          ),
          const SizedBox(height: 12),
          Text(
            '$minutes:$seconds',
            style: Theme.of(context).textTheme.headlineMedium,
          ),
          const Text(
            'Hết giờ mà chưa xác nhận, router tự khôi phục IP cũ.',
            textAlign: TextAlign.center,
          ),
        ],
      ),
      actions: [
        TextButton(
          onPressed: () => Navigator.of(context).pop(false),
          child: const Text('Dừng chờ'),
        ),
      ],
    );
  }
}
