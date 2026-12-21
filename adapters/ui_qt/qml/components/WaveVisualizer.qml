import QtQuick
import QtQuick.Controls
import ".."

Item {
    id: root

    property bool active: bridge.isPlaying
    property color waveColor: Theme.accent
    property color waveColorSecondary: Theme.accentHover
    property color gridColor: Theme.textMuted
    // 0: Fluid Wave, 1: Spectrum Bars, 2: Mirror Bars, 3: Radial Pulse
    property int visualizerStyle: bridge.visualizerStyle
    property bool syncStyleWithBridge: true
    property real currentAmplitude: 0.0
    property real phase: 0.0

    onVisualizerStyleChanged: waveCanvas.requestPaint()

    property color backgroundColor: Theme.surfaceElevated
    property color borderColor: Theme.panelBorder
    property int visualizerRadius: Theme.cornerRadiusSmall
    property int visualizerBorderWidth: 1

    readonly property var styleLabels: [
        "Fluid Waveform",
        "Spectrum Bars",
        "Mirror Bars",
        "Radial Pulse"
    ]

    implicitWidth: 280
    implicitHeight: 70
    clip: true

    Connections {
        target: bridge
        function onVisualizerDataChanged() {
            if (root.visible) {
                waveCanvas.requestPaint();
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        color: root.backgroundColor
        radius: root.visualizerRadius
        border.color: root.borderColor
        border.width: root.visualizerBorderWidth

        Canvas {
            id: waveCanvas
            anchors.fill: parent
            anchors.margins: 4
            antialiasing: true
            renderTarget: Canvas.FramebufferObject

            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()

            onPaint: {
                var ctx = getContext("2d");
                ctx.reset();
                ctx.clearRect(0, 0, width, height);

                var w = width;
                var h = height;
                if (w <= 0 || h <= 0) return;

                var midY = h * 0.5;
                var realLevel = bridge.visualizerLevel;
                var amp = Math.max(root.currentAmplitude, realLevel);
                var realWave = bridge.visualizerWaveform;
                var realBands = bridge.visualizerBands;
                var realPeaks = bridge.visualizerPeaks;
                var hasBands = realBands && realBands.length > 0;
                var hasRealAudio = hasBands && amp > 0.004;

                var accentR = root.waveColor.r;
                var accentG = root.waveColor.g;
                var accentB = root.waveColor.b;
                var secR = root.waveColorSecondary.r;
                var secG = root.waveColorSecondary.g;
                var secB = root.waveColorSecondary.b;

                if (root.visualizerStyle === 0) {
                    // Style 0: Fluid Waveform with mirrored reflection
                    var maxWaveH = h * 0.42 * (hasRealAudio ? Math.min(1.0, amp * 1.45 + 0.14) : amp * 0.4);

                    if (hasRealAudio && realWave && realWave.length >= 16) {
                        var wavePts = realWave.length;

                        // Subtle mirrored reflection fill
                        ctx.beginPath();
                        ctx.moveTo(0, midY);
                        for (var r = 0; r < wavePts; ++r) {
                            var rx = (r / (wavePts - 1)) * w;
                            var ry = midY + realWave[r] * (maxWaveH * 0.55);
                            ctx.lineTo(rx, ry);
                        }
                        ctx.lineTo(w, midY);
                        ctx.closePath();
                        var refGrad = ctx.createLinearGradient(0, midY, 0, h);
                        refGrad.addColorStop(0, Qt.rgba(secR, secG, secB, 0.14));
                        refGrad.addColorStop(1, Qt.rgba(secR, secG, secB, 0.0));
                        ctx.fillStyle = refGrad;
                        ctx.fill();

                        // Primary gradient area fill
                        ctx.beginPath();
                        for (var i = 0; i < wavePts; ++i) {
                            var px = (i / (wavePts - 1)) * w;
                            var py = midY - realWave[i] * maxWaveH;
                            if (i === 0) {
                                ctx.moveTo(px, py);
                            } else {
                                var prevX = ((i - 1) / (wavePts - 1)) * w;
                                var prevY = midY - realWave[i - 1] * maxWaveH;
                                ctx.quadraticCurveTo(prevX, prevY, (prevX + px) * 0.5, (prevY + py) * 0.5);
                            }
                        }
                        ctx.lineTo(w, midY);
                        ctx.lineTo(0, midY);
                        ctx.closePath();
                        var waveGrad = ctx.createLinearGradient(0, midY - maxWaveH, 0, midY);
                        waveGrad.addColorStop(0, Qt.rgba(accentR, accentG, accentB, 0.34));
                        waveGrad.addColorStop(1, Qt.rgba(secR, secG, secB, 0.03));
                        ctx.fillStyle = waveGrad;
                        ctx.fill();

                        // Crisp smooth foreground curve
                        ctx.beginPath();
                        for (var j = 0; j < wavePts; ++j) {
                            var x2 = (j / (wavePts - 1)) * w;
                            var y2 = midY - realWave[j] * maxWaveH;
                            if (j === 0) {
                                ctx.moveTo(x2, y2);
                            } else {
                                var px2 = ((j - 1) / (wavePts - 1)) * w;
                                var py2 = midY - realWave[j - 1] * maxWaveH;
                                ctx.quadraticCurveTo(px2, py2, (px2 + x2) * 0.5, (py2 + y2) * 0.5);
                            }
                        }
                        ctx.lineWidth = Math.max(1.8, Math.min(2.6, h * 0.025));
                        ctx.strokeStyle = root.waveColor;
                        ctx.stroke();
                    } else {
                        // Gentle resting wave
                        ctx.beginPath();
                        ctx.moveTo(0, midY);
                        for (var x = 0; x <= w; x += 3) {
                            var y = midY + Math.sin(x * 0.024 + root.phase) * maxWaveH * 0.45
                                         + Math.sin(x * 0.011 - root.phase * 0.8) * maxWaveH * 0.25;
                            ctx.lineTo(x, y);
                        }
                        ctx.lineWidth = 1.6;
                        ctx.strokeStyle = Qt.rgba(accentR, accentG, accentB, 0.45);
                        ctx.stroke();
                    }

                    // Center reference line
                    ctx.beginPath();
                    ctx.moveTo(0, midY);
                    ctx.lineTo(w, midY);
                    ctx.lineWidth = 1;
                    ctx.strokeStyle = Qt.rgba(accentR, accentG, accentB, 0.16);
                    ctx.stroke();

                } else if (root.visualizerStyle === 1) {
                    // Style 1: Pro Bottom-Anchored Spectrum Bars + Peak Hold + Reflection
                    var barCount = hasBands ? realBands.length : 48;
                    var spacing = w >= 420 ? 3 : 2;
                    var barWidth = Math.max(2, (w - (barCount - 1) * spacing) / barCount);
                    var hasReflection = h >= 110;
                    var baselineY = hasReflection ? h * 0.80 : h - 2;
                    var maxBarH = baselineY - 4;

                    // Subtle horizontal dB grid lines when tall enough
                    if (h >= 120) {
                        ctx.lineWidth = 1;
                        ctx.strokeStyle = Qt.rgba(root.gridColor.r, root.gridColor.g, root.gridColor.b, 0.14);
                        var gridFracs = [0.25, 0.5, 0.75];
                        for (var g = 0; g < gridFracs.length; ++g) {
                            var gy = Math.round(baselineY - maxBarH * gridFracs[g]) + 0.5;
                            ctx.beginPath();
                            ctx.moveTo(0, gy);
                            ctx.lineTo(w, gy);
                            ctx.stroke();
                        }
                    }

                    for (var b = 0; b < barCount; ++b) {
                        var val = hasBands ? realBands[b] : 0.0;
                        var peak = (realPeaks && realPeaks.length > b) ? realPeaks[b] : val;
                        if (!hasRealAudio) {
                            var norm = b / Math.max(1, barCount - 1);
                            val = Math.sin(norm * Math.PI) * (0.25 + 0.25 * Math.sin(b * 0.35 + root.phase * 1.2)) * amp * 0.25;
                            peak = val;
                        }

                        var barH = Math.max(2, val * maxBarH);
                        var barX = b * (barWidth + spacing);
                        var barY = baselineY - barH;

                        var barGrad = ctx.createLinearGradient(barX, barY, barX, baselineY);
                        barGrad.addColorStop(0.0, root.waveColorSecondary);
                        barGrad.addColorStop(0.55, root.waveColor);
                        barGrad.addColorStop(1.0, Qt.rgba(accentR, accentG, accentB, 0.45));
                        ctx.fillStyle = barGrad;

                        var rad = Math.min(barWidth * 0.4, 2.0);
                        ctx.beginPath();
                        ctx.moveTo(barX + rad, barY);
                        ctx.lineTo(barX + barWidth - rad, barY);
                        ctx.quadraticCurveTo(barX + barWidth, barY, barX + barWidth, barY + rad);
                        ctx.lineTo(barX + barWidth, baselineY);
                        ctx.lineTo(barX, baselineY);
                        ctx.lineTo(barX, barY + rad);
                        ctx.quadraticCurveTo(barX, barY, barX + rad, barY);
                        ctx.closePath();
                        ctx.fill();

                        // Falling peak-hold cap
                        if (peak > 0.02) {
                            var peakY = Math.max(2, baselineY - peak * maxBarH - 2);
                            ctx.fillStyle = Qt.rgba(root.waveColorSecondary.r, root.waveColorSecondary.g, root.waveColorSecondary.b, 0.92);
                            ctx.fillRect(barX, peakY, barWidth, 2);
                        }

                        // Mirror reflection beneath baseline
                        if (hasReflection && val > 0.01) {
                            var refH = Math.min(h - baselineY - 2, barH * 0.32);
                            var refGradBar = ctx.createLinearGradient(barX, baselineY + 1, barX, baselineY + 1 + refH);
                            refGradBar.addColorStop(0, Qt.rgba(accentR, accentG, accentB, 0.24));
                            refGradBar.addColorStop(1, Qt.rgba(accentR, accentG, accentB, 0.0));
                            ctx.fillStyle = refGradBar;
                            ctx.fillRect(barX, baselineY + 1, barWidth, refH);
                        }
                    }

                    // Baseline hairline
                    ctx.beginPath();
                    ctx.moveTo(0, baselineY + 0.5);
                    ctx.lineTo(w, baselineY + 0.5);
                    ctx.lineWidth = 1;
                    ctx.strokeStyle = Qt.rgba(accentR, accentG, accentB, 0.25);
                    ctx.stroke();

                } else if (root.visualizerStyle === 2) {
                    // Style 2: Symmetric Mirror Bars
                    var mCount = hasBands ? realBands.length : 48;
                    var mSpacing = w >= 420 ? 3 : 2;
                    var mWidth = Math.max(2, (w - (mCount - 1) * mSpacing) / mCount);
                    var mMaxH = h * 0.88;

                    for (var m = 0; m < mCount; ++m) {
                        var mVal = hasBands ? realBands[m] : 0.0;
                        var mPeak = (realPeaks && realPeaks.length > m) ? realPeaks[m] : mVal;
                        if (!hasRealAudio) {
                            var mn = m / Math.max(1, mCount - 1);
                            mVal = Math.sin(mn * Math.PI) * (0.2 + 0.2 * Math.sin(m * 0.4 + root.phase * 1.4)) * amp * 0.25;
                            mPeak = mVal;
                        }

                        var mh = Math.max(3, mVal * mMaxH);
                        var mx = m * (mWidth + mSpacing);
                        var my = midY - mh * 0.5;
                        var mRad = Math.min(mWidth * 0.5, 2.5);

                        var mGrad = ctx.createLinearGradient(mx, my, mx, my + mh);
                        mGrad.addColorStop(0.0, root.waveColorSecondary);
                        mGrad.addColorStop(0.5, root.waveColor);
                        mGrad.addColorStop(1.0, root.waveColorSecondary);
                        ctx.fillStyle = mGrad;

                        ctx.beginPath();
                        ctx.moveTo(mx + mRad, my);
                        ctx.lineTo(mx + mWidth - mRad, my);
                        ctx.quadraticCurveTo(mx + mWidth, my, mx + mWidth, my + mRad);
                        ctx.lineTo(mx + mWidth, my + mh - mRad);
                        ctx.quadraticCurveTo(mx + mWidth, my + mh, mx + mWidth - mRad, my + mh);
                        ctx.lineTo(mx + mRad, my + mh);
                        ctx.quadraticCurveTo(mx, my + mh, mx, my + mh - mRad);
                        ctx.lineTo(mx, my + mRad);
                        ctx.quadraticCurveTo(mx, my, mx + mRad, my);
                        ctx.closePath();
                        ctx.fill();

                        if (mPeak > 0.03 && h >= 80) {
                            var pOff = mPeak * mMaxH * 0.5 + 2;
                            ctx.fillStyle = Qt.rgba(secR, secG, secB, 0.78);
                            ctx.fillRect(mx, Math.max(1, midY - pOff), mWidth, 1.5);
                            ctx.fillRect(mx, Math.min(h - 2, midY + pOff - 1.5), mWidth, 1.5);
                        }
                    }

                } else {
                    // Style 3: Radial Pulse Ring
                    var cx = w * 0.5;
                    var cy = h * 0.5;
                    var minDim = Math.min(w, h);
                    var baseRadius = minDim * 0.24;
                    var maxSpike = minDim * 0.23;
                    var ringBands = hasBands ? realBands.length : 48;

                    // Soft inner energy halo
                    var haloGrad = ctx.createRadialGradient(cx, cy, baseRadius * 0.15, cx, cy, baseRadius + maxSpike * Math.min(1.0, amp * 1.2));
                    haloGrad.addColorStop(0.0, Qt.rgba(accentR, accentG, accentB, 0.22 * Math.max(0.25, amp)));
                    haloGrad.addColorStop(0.7, Qt.rgba(secR, secG, secB, 0.07 * Math.max(0.25, amp)));
                    haloGrad.addColorStop(1.0, Qt.rgba(accentR, accentG, accentB, 0.0));
                    ctx.fillStyle = haloGrad;
                    ctx.beginPath();
                    ctx.arc(cx, cy, baseRadius + maxSpike, 0, Math.PI * 2);
                    ctx.fill();

                    // Base circle
                    ctx.beginPath();
                    ctx.arc(cx, cy, baseRadius, 0, Math.PI * 2);
                    ctx.lineWidth = 1.5;
                    ctx.strokeStyle = Qt.rgba(accentR, accentG, accentB, 0.40);
                    ctx.stroke();

                    // Radial frequency spokes mirrored around circle
                    ctx.lineWidth = Math.max(1.8, (2 * Math.PI * baseRadius) / (ringBands * 2.1));
                    ctx.lineCap = "round";
                    for (var k = 0; k < ringBands; ++k) {
                        var kv = hasBands ? realBands[k] : 0.0;
                        if (!hasRealAudio) {
                            kv = (0.12 + 0.12 * Math.sin(k * 0.4 + root.phase)) * amp * 0.4;
                        }
                        var angle = (k / ringBands) * Math.PI * 2 - Math.PI * 0.5;
                        var r0 = baseRadius + 2;
                        var r1 = r0 + Math.max(2, kv * maxSpike);
                        var sx = cx + Math.cos(angle) * r0;
                        var sy = cy + Math.sin(angle) * r0;
                        var ex = cx + Math.cos(angle) * r1;
                        var ey = cy + Math.sin(angle) * r1;

                        var spokeGrad = ctx.createLinearGradient(sx, sy, ex, ey);
                        spokeGrad.addColorStop(0, Qt.rgba(accentR, accentG, accentB, 0.65));
                        spokeGrad.addColorStop(1, root.waveColorSecondary);
                        ctx.strokeStyle = spokeGrad;

                        ctx.beginPath();
                        ctx.moveTo(sx, sy);
                        ctx.lineTo(ex, ey);
                        ctx.stroke();
                    }
                    ctx.lineCap = "butt";
                }
            }
        }

        // Animation drive timer for smooth phase rotation & decay
        Timer {
            id: animTimer
            interval: 33
            running: root.visible && (root.active || root.currentAmplitude > 0.005)
            repeat: true
            onTriggered: {
                root.phase += 0.08;
                var targetAmp = root.active ? 1.0 : 0.0;
                root.currentAmplitude += (targetAmp - root.currentAmplitude) * 0.12;
                if (Math.abs(targetAmp - root.currentAmplitude) < 0.005) {
                    root.currentAmplitude = targetAmp;
                }
                waveCanvas.requestPaint();
            }
        }

        // Click to cycle visualizer style
        MouseArea {
            id: waveMouse
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: {
                var nextStyle = (root.visualizerStyle + 1) % 4;
                if (root.syncStyleWithBridge) {
                    bridge.setVisualizerStyle(nextStyle);
                } else {
                    root.visualizerStyle = nextStyle;
                }
                waveCanvas.requestPaint();
            }
        }

        ToolTip.visible: waveMouse.containsMouse
        ToolTip.text: root.styleLabels[root.visualizerStyle % 4] + " • Click to switch style"
    }
}
