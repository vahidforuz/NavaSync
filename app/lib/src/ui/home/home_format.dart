// Text helpers of the home screen (pure; tested).

const _months = [
  'Jan',
  'Feb',
  'Mar',
  'Apr',
  'May',
  'Jun',
  'Jul',
  'Aug',
  'Sep',
  'Oct',
  'Nov',
  'Dec',
];

String _two(int v) => v.toString().padLeft(2, '0');

/// "Today, 14:05", "Yesterday, 09:30", "3 days ago", "12 Dec 2026".
String formatOpened(DateTime t, {required DateTime now}) {
  final day = DateTime(t.year, t.month, t.day);
  final today = DateTime(now.year, now.month, now.day);
  final days = today.difference(day).inDays;
  if (days <= 0) return 'Today, ${_two(t.hour)}:${_two(t.minute)}';
  if (days == 1) return 'Yesterday, ${_two(t.hour)}:${_two(t.minute)}';
  if (days < 7) return '$days days ago';
  return '${t.day} ${_months[t.month - 1]} ${t.year}';
}

/// "1 page", "12 pages", or empty when unknown.
String formatPages(int pages) =>
    pages <= 0 ? '' : '$pages page${pages == 1 ? '' : 's'}';

/// A greeting for the time of day.
String greeting(DateTime now) => now.hour < 5
    ? 'Good evening'
    : now.hour < 12
    ? 'Good morning'
    : now.hour < 18
    ? 'Good afternoon'
    : 'Good evening';
