import 'package:flutter/material.dart';

import 'src/native/engine.dart';

void main() {
  runApp(const NavaSyncApp());
}

/// Engine integration check: loads the native library and reports its
/// state. Replaced by the complete workspace in the next step.
class NavaSyncApp extends StatelessWidget {
  const NavaSyncApp({super.key});

  @override
  Widget build(BuildContext context) {
    String status;
    try {
      final e = NativeEngine.create();
      status = 'NavaSync engine ${e.engineVersion} loaded from ${e.libraryPath}';
      e.dispose();
    } catch (err) {
      status = 'Engine not available: $err';
    }
    return MaterialApp(
      title: 'NavaSync',
      home: Scaffold(body: Center(child: SelectableText(status))),
    );
  }
}
