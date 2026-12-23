// Text controllers and single submission for dialogs shown by plain
// functions (showDialog).
//
// A dialog route keeps building its content during its exit transition,
// after the Future returned by showDialog has completed: when its animation
// reverses the route rebuilds and its focus scope stops accepting focus, so
// a focused TextField rebuilds with its controller. A controller created by
// the calling function and disposed as soon as showDialog returns is then
// used after being disposed; the exception thrown while building leaves the
// element tree inconsistent (inherited-widget dependents that are no longer
// below their ancestor), which surfaces as framework assertions and the red
// error screen.
//
// DialogTextControllers ties the controllers to the dialog content: they
// are created with it and disposed in State.dispose, which runs only when
// the route's widgets are unmounted, after the transition.

import 'package:flutter/material.dart';

class DialogTextControllers extends StatefulWidget {
  const DialogTextControllers({super.key, required this.initial, required this.builder});

  /// Initial texts, one controller each (in this order).
  final List<String> initial;

  /// [pop] closes the dialog with a result at most once: a second tap that
  /// arrives before the closing route ignores input does nothing.
  final Widget Function(BuildContext context, List<TextEditingController> controllers, void Function([Object? result]) pop)
      builder;

  @override
  State<DialogTextControllers> createState() => _DialogTextControllersState();
}

class _DialogTextControllersState extends State<DialogTextControllers> {
  late final List<TextEditingController> _controllers = [
    for (final t in widget.initial) TextEditingController(text: t),
  ];
  bool _closed = false;

  void _pop([Object? result]) {
    if (_closed || !mounted) return;
    _closed = true;
    Navigator.of(context).pop(result);
  }

  @override
  void dispose() {
    for (final c in _controllers) {
      c.dispose();
    }
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => widget.builder(context, _controllers, _pop);
}

/// A one-field text dialog: the text, or null when cancelled.
Future<String?> showTextFieldDialog(
  BuildContext context, {
  required String title,
  String initial = '',
  String action = 'Save',
  int maxLines = 1,
}) =>
    showDialog<String>(
      context: context,
      builder: (_) => DialogTextControllers(
        initial: [initial],
        builder: (d, c, pop) => AlertDialog(
          title: Text(title),
          content: TextField(controller: c.single, autofocus: true, maxLines: maxLines),
          actions: [
            TextButton(onPressed: pop, child: const Text('Cancel')),
            FilledButton(onPressed: () => pop(c.single.text), child: Text(action)),
          ],
        ),
      ),
    );
