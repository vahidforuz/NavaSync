// Step 23.1: microphone permission and Android input devices.
//
// Android asks for RECORD_AUDIO at run time through the navasync/microphone
// channel (MicrophoneAccess.kt). Desktop Linux has no per-app microphone
// permission: the sound server decides, and a refusal surfaces as an error
// when the stream is opened.

import 'dart:io' show Platform;

import 'package:flutter/services.dart';

import 'pitch_models.dart';

enum MicrophonePermission {
  granted,
  denied,
  permanentlyDenied,
  notDetermined,
  unsupported;

  static MicrophonePermission parse(String? s) => switch (s) {
    'granted' => granted,
    'denied' => denied,
    'permanentlyDenied' => permanentlyDenied,
    'notDetermined' => notDetermined,
    _ => unsupported,
  };
}

/// Platform access to the microphone permission (replaceable in tests).
class MicrophoneAccess {
  const MicrophoneAccess();

  static const _channel = MethodChannel('navasync/microphone');

  bool get _android => Platform.isAndroid;

  /// True where the app itself must ask for the permission.
  bool get asksPermission => _android;

  Future<MicrophonePermission> status() async {
    if (!_android) return MicrophonePermission.granted;
    try {
      return MicrophonePermission.parse(await _channel.invokeMethod<String>('status'));
    } on MissingPluginException {
      return MicrophonePermission.unsupported;
    }
  }

  /// Shows the system dialog when the permission can still be asked for.
  Future<MicrophonePermission> request() async {
    if (!_android) return MicrophonePermission.granted;
    try {
      return MicrophonePermission.parse(await _channel.invokeMethod<String>('request'));
    } on MissingPluginException {
      return MicrophonePermission.unsupported;
    }
  }

  /// Opens the app's system settings (permanently denied permission).
  Future<void> openSettings() async {
    if (!_android) return;
    try {
      await _channel.invokeMethod<bool>('openSettings');
    } on MissingPluginException {
      // Nothing to open.
    }
  }

  /// Android input devices (AudioManager); empty elsewhere.
  Future<List<InputDeviceInfo>> androidInputDevices() async {
    if (!_android) return const [];
    try {
      final list = await _channel.invokeListMethod<Map<Object?, Object?>>('inputDevices') ?? const [];
      return [
        for (final d in list)
          InputDeviceInfo(id: '${d['id']}', name: '${d['name']}'),
      ];
    } on MissingPluginException {
      return const [];
    }
  }
}
