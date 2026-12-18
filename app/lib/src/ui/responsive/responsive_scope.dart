// Makes the current form factor available below the workspace shell, so
// shared widgets (the digital score pane, the annotation toolbar) can adapt
// without knowing which shell hosts them.

import 'package:flutter/widgets.dart';

import 'form_factor.dart';

class ResponsiveScope extends InheritedWidget {
  const ResponsiveScope({
    super.key,
    required this.formFactor,
    required super.child,
  });

  final FormFactor formFactor;

  /// Desktop when there is no scope (dialogs, tests of single widgets).
  static FormFactor of(BuildContext context) =>
      context
          .dependOnInheritedWidgetOfExactType<ResponsiveScope>()
          ?.formFactor ??
      FormFactor.desktop;

  @override
  bool updateShouldNotify(ResponsiveScope old) => old.formFactor != formFactor;
}
