// The blend-mode benchmark, Flutter side (see ../README.md). The same scene
// as ../campello/main.cpp: a grid of colours, then LAYERS layers each
// composited with MODE, each a moving disc and bar. Every frame repaints.
// Prints one line of results after BENCH_SECONDS seconds and exits.
//
//   MODE=multiply LAYERS=16 BENCH_SECONDS=10 <the profile build's binary>
// (../run_flutter.sh sweeps the modes).

import 'dart:io';
import 'dart:math' as math;
import 'dart:ui' as ui;

import 'package:flutter/scheduler.dart';
import 'package:flutter/widgets.dart';

final String modeName = Platform.environment['MODE'] ?? 'multiply';
final int layers = int.parse(Platform.environment['LAYERS'] ?? '16');
final int seconds = int.parse(Platform.environment['BENCH_SECONDS'] ?? '10');
const int warmupSeconds = 2;

ui.BlendMode get mode => ui.BlendMode.values.firstWhere((m) => m.name == modeName);

void main() {
  runApp(const Bench());
}

class Bench extends StatefulWidget {
  const Bench({super.key});
  @override
  State<Bench> createState() => _BenchState();
}

class _BenchState extends State<Bench> with SingleTickerProviderStateMixin {
  late final Ticker ticker;
  final ValueNotifier<double> time = ValueNotifier(0);
  final List<FrameTiming> timings = [];
  Duration? start;

  @override
  void initState() {
    super.initState();
    ticker = createTicker((elapsed) {
      time.value = elapsed.inMicroseconds / 1e6;
      if (elapsed.inSeconds >= warmupSeconds + seconds) finish();
    })..start();
    SchedulerBinding.instance.addTimingsCallback(onTimings);
  }

  void onTimings(List<FrameTiming> list) {
    if (time.value >= warmupSeconds) timings.addAll(list);
  }

  bool done = false;
  void finish() {
    if (done) return;
    done = true;
    ticker.stop();
    double avg(Iterable<double> v) => v.isEmpty ? 0 : v.reduce((a, b) => a + b) / v.length;
    double pct(List<double> v, double p) {
      if (v.isEmpty) return 0;
      v.sort();
      return v[math.min(v.length - 1, (v.length * p).floor())];
    }
    final raster = timings.map((t) => t.rasterDuration.inMicroseconds / 1000.0).toList();
    final total = timings.map((t) => t.totalSpan.inMicroseconds / 1000.0).toList();
    final view = WidgetsBinding.instance.platformDispatcher.views.first;
    final px = view.physicalSize;
    stdout.writeln('RESULT flutter mode=$modeName layers=$layers '
        'size=${px.width.toInt()}x${px.height.toInt()} frames=${timings.length} '
        'fps=${(timings.length / seconds).toStringAsFixed(1)} '
        'raster_avg_ms=${avg(raster).toStringAsFixed(2)} raster_p90_ms=${pct(raster, 0.9).toStringAsFixed(2)} '
        'total_avg_ms=${avg(total).toStringAsFixed(2)}');
    exit(0);
  }

  @override
  Widget build(BuildContext context) {
    return CustomPaint(painter: ScenePainter(time), size: Size.infinite);
  }
}

class ScenePainter extends CustomPainter {
  ScenePainter(this.time) : super(repaint: time);
  final ValueNotifier<double> time;

  static Color hue(double h, double alpha) => HSVColor.fromAHSV(alpha, (h * 360) % 360, 0.8, 0.9).toColor();

  @override
  void paint(Canvas canvas, Size size) {
    final t = time.value;
    // The background: a 16 x 9 grid of colours.
    const cols = 16, rows = 9;
    final cw = size.width / cols, ch = size.height / rows;
    for (var y = 0; y < rows; ++y) {
      for (var x = 0; x < cols; ++x) {
        canvas.drawRect(Rect.fromLTWH(x * cw, y * ch, cw, ch), Paint()..color = hue((x + y * cols) / (cols * rows), 1));
      }
    }
    final whole = Offset.zero & size;
    for (var i = 0; i < layers; ++i) {
      canvas.saveLayer(whole, Paint()..blendMode = mode);
      final c = Offset(size.width / 2 + size.width * 0.3 * math.sin(t + i), size.height / 2 + size.height * 0.3 * math.cos(1.3 * t + i));
      canvas.drawCircle(c, size.height * 0.25, Paint()..color = hue(i / layers, 0.8));
      canvas.drawRect(Rect.fromLTWH(0, (size.height * (0.5 + 0.45 * math.sin(0.7 * t + i))), size.width, size.height * 0.05),
          Paint()..color = hue(i / layers + 0.5, 0.6));
      canvas.restore();
    }
  }

  @override
  bool shouldRepaint(ScenePainter old) => false;
}
