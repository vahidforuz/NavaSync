// navasync.parameters/1: every engine parameter with its current value.

import 'pipeline.dart';

class ParameterInfo {
  ParameterInfo({
    required this.name,
    required this.stage,
    required this.type,
    required this.value,
    required this.defaultValue,
    this.min,
    this.max,
    this.options = const [],
    this.description = '',
  });

  factory ParameterInfo.fromJson(Map<String, dynamic> j) => ParameterInfo(
        name: j['name'] as String,
        stage: Stage.byId((j['stage'] as num).toInt()),
        type: j['type'] as String? ?? 'number',
        value: j['value'] as String? ?? '',
        defaultValue: j['default'] as String? ?? '',
        min: (j['min'] as num?)?.toDouble(),
        max: (j['max'] as num?)?.toDouble(),
        options: (j['options'] as List<dynamic>? ?? const []).cast<String>(),
        description: j['description'] as String? ?? '',
      );

  final String name;
  final Stage stage;
  final String type; // number | integer | bool | enum
  final String value;
  final String defaultValue;
  final double? min;
  final double? max;
  final List<String> options;
  final String description;

  bool get isDefault => _same(value, defaultValue);

  static bool _same(String a, String b) {
    if (a == b) return true;
    final x = double.tryParse(a), y = double.tryParse(b);
    return x != null && y != null && x == y;
  }
}

List<ParameterInfo> parseParameters(Map<String, dynamic> json) => [
      for (final p in (json['parameters'] as List<dynamic>? ?? const []).cast<Map<String, dynamic>>())
        ParameterInfo.fromJson(p),
    ];
