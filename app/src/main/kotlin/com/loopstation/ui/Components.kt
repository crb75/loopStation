package com.loopstation.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.drag
import androidx.compose.foundation.gestures.waitForUpOrCancellation
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

val Bg = Color(0xFF101114)
val Panel = Color(0xFF1B1D22)
val PanelHi = Color(0xFF2A2D34)
val Red = Color(0xFFFF3B30)
val Green = Color(0xFF34C759)
val Amber = Color(0xFFFFB300)
val Cyan = Color(0xFF4FC3F7)
val TextHi = Color(0xFFF2F3F5)
val TextDim = Color(0xFF8A8F98)

/** Déclenche à l'appui (et non au relâchement) : indispensable pour le calage rythmique. */
fun Modifier.onPress(enabled: Boolean = true, action: () -> Unit): Modifier =
    if (!enabled) this else pointerInput(Unit) {
        awaitEachGesture {
            awaitFirstDown().consume()
            action()
        }
    }

@Composable
fun Chip(
    label: String,
    active: Boolean,
    modifier: Modifier = Modifier,
    color: Color = Cyan,
    enabled: Boolean = true,
    onLongClick: (() -> Unit)? = null,
    immediate: Boolean = false,
    onClick: () -> Unit,
) {
    val click by rememberUpdatedState(onClick)
    val long by rememberUpdatedState(onLongClick)
    Box(
        modifier
            .clip(RoundedCornerShape(8.dp))
            .background(if (active) color.copy(alpha = 0.22f) else PanelHi)
            .border(1.dp, if (active) color else Color.Transparent, RoundedCornerShape(8.dp))
            .pointerInput(enabled, immediate) {
                if (!enabled) return@pointerInput
                if (immediate) {
                    awaitEachGesture {
                        awaitFirstDown().consume()
                        click()
                        // appui maintenu : action secondaire
                        if (long != null && withTimeoutOrNull(700) { waitForUpOrCancellation(); true } == null) long?.invoke()
                    }
                } else {
                    detectTapGestures(onTap = { click() }, onLongPress = { (long ?: click)() })
                }
            }
            .padding(horizontal = 8.dp, vertical = 8.dp),
        contentAlignment = Alignment.Center,
    ) {
        Text(
            label,
            color = if (!enabled) TextDim.copy(alpha = 0.5f) else if (active) color else TextHi,
            fontSize = 11.sp,
            fontWeight = FontWeight.SemiBold,
            maxLines = 1,
            textAlign = TextAlign.Center,
        )
    }
}

/**
 * Maintien de crête d'un vumètre : garde le niveau le plus haut atteint pendant [HOLD_NANOS],
 * puis le laisse redescendre jusqu'au niveau courant.
 */
class PeakHold {
    private var value = 0f
    private var heldAt = 0L
    private var last = 0L

    /** À appeler à chaque image avec le niveau courant et l'heure de l'image ; renvoie la crête à afficher. */
    fun update(level: Float, nowNanos: Long): Float {
        val l = level.coerceIn(0f, 1f)
        if (l >= value) {
            value = l
            heldAt = nowNanos
        } else if (nowNanos - heldAt > HOLD_NANOS) {
            val dt = ((nowNanos - last).coerceIn(0L, 100_000_000L)) / 1e9f
            value = (value - FALL_PER_SECOND * dt).coerceAtLeast(l)
        }
        last = nowNanos
        return value
    }

    companion object {
        const val HOLD_NANOS = 1_200_000_000L
        const val FALL_PER_SECOND = 1.5f
    }
}

/**
 * Barre de niveau. Avec [nowNanos] (l'heure de l'image en cours), un repère de crête reste un
 * instant au niveau le plus haut atteint.
 */
@Composable
fun LevelBar(level: Float, modifier: Modifier = Modifier, height: Dp = 6.dp, nowNanos: Long? = null) {
    val hold = remember { PeakHold() }
    val peak = if (nowNanos != null) hold.update(level, nowNanos) else 0f
    Canvas(modifier.height(height).fillMaxWidth()) {
        val r = CornerRadius(size.height / 2)
        drawRoundRect(PanelHi, cornerRadius = r)
        val l = level.coerceIn(0f, 1f)
        fun colorOf(v: Float) = if (v > 0.9f) Red else if (v > 0.6f) Amber else Green
        if (l > 0.01f) {
            drawRoundRect(colorOf(l), size = Size(size.width * l, size.height), cornerRadius = r)
        }
        if (peak > 0.02f) {
            val w = 2.dp.toPx()
            drawRect(
                colorOf(peak),
                topLeft = Offset((size.width * peak - w).coerceIn(0f, size.width - w), 0f),
                size = Size(w, size.height),
            )
        }
    }
}

/**
 * Réduction de gain du limiteur : la barre se remplit depuis la droite, pleine à [fullDb] dB retirés.
 * [reductionDb] est négatif ou nul. [heldDb], s'il est donné, place un repère à la plus forte
 * réduction récente (voir [PeakHold]).
 */
@Composable
fun ReductionBar(reductionDb: Float, modifier: Modifier = Modifier, fullDb: Float = 12f, heldDb: Float = 0f) {
    Canvas(modifier.height(6.dp).fillMaxWidth()) {
        val r = CornerRadius(size.height / 2)
        drawRoundRect(PanelHi, cornerRadius = r)
        val l = (-reductionDb / fullDb).coerceIn(0f, 1f)
        if (l > 0.01f) {
            val w = size.width * l
            drawRoundRect(
                if (l > 0.5f) Red else Amber,
                topLeft = Offset(size.width - w, 0f), size = Size(w, size.height), cornerRadius = r,
            )
        }
        val held = (-heldDb / fullDb).coerceIn(0f, 1f)
        if (held > 0.01f) {
            val mw = 2.dp.toPx()
            drawRect(
                if (held > 0.5f) Red else Amber,
                topLeft = Offset((size.width * (1 - held)).coerceIn(0f, size.width - mw), 0f),
                size = Size(mw, size.height),
            )
        }
    }
}

/** Réduction du compresseur qui remplit toute la hauteur de la barre d'une tranche, en dB. */
const val REDUCTION_FULL_DB = 24f

/**
 * Fader vertical avec vumètre intégré. Avec [nowNanos] (l'heure de l'image en cours), un repère
 * de crête reste un instant au niveau le plus haut atteint.
 * [reductionDb] (négatif ou nul) est la réduction du compresseur de la piste : une fine barre ambre
 * descend du haut, à droite du vumètre, sur toute la hauteur à [REDUCTION_FULL_DB] dB retirés.
 */
@Composable
fun Fader(
    value: Float, peak: Float, color: Color, modifier: Modifier = Modifier, nowNanos: Long? = null,
    reductionDb: Float = 0f, onChange: (Float) -> Unit,
) {
    val change by rememberUpdatedState(onChange)
    val hold = remember { PeakHold() }
    val held = if (nowNanos != null) hold.update(peak, nowNanos) else 0f
    val reductionHold = remember { PeakHold() }
    val reduction = (-reductionDb / REDUCTION_FULL_DB).coerceIn(0f, 1f)
    val reductionHeld = if (nowNanos != null) reductionHold.update(reduction, nowNanos) else reduction
    Canvas(
        modifier.pointerInput(Unit) {
            val pad = 12.dp.toPx()
            fun set(y: Float) = change((1f - (y - pad) / (size.height - 2 * pad)).coerceIn(0f, 1f))
            awaitEachGesture {
                val down = awaitFirstDown()
                down.consume()
                set(down.position.y)
                drag(down.id) {
                    set(it.position.y)
                    it.consume()
                }
            }
        }
    ) {
        val pad = 12.dp.toPx()
        val slotW = 8.dp.toPx()
        val h = size.height - 2 * pad
        val x = (size.width - slotW) / 2
        drawRoundRect(Color.Black, Offset(x, pad), Size(slotW, h), CornerRadius(slotW / 2))
        val p = peak.coerceIn(0f, 1f)
        if (p > 0.01f) {
            drawRoundRect(
                if (p > 0.9f) Red else Green,
                Offset(x, pad + h * (1 - p)), Size(slotW, h * p), CornerRadius(slotW / 2),
            )
        }
        if (held > 0.02f) {
            val mh = 2.dp.toPx()
            drawRect(
                if (held > 0.9f) Red else Green,
                Offset(x, (pad + h * (1 - held)).coerceIn(pad, pad + h - mh)), Size(slotW, mh),
            )
        }
        if (reductionHeld > 0.004f) {
            // réduction du compresseur : elle « pend » du haut, comme sur une console
            val rw = 3.dp.toPx()
            val rx = x + slotW + 3.dp.toPx()
            drawRoundRect(Color.Black, Offset(rx, pad), Size(rw, h), CornerRadius(rw / 2))
            if (reduction > 0.004f) {
                drawRoundRect(Amber, Offset(rx, pad), Size(rw, (h * reduction).coerceAtLeast(rw)), CornerRadius(rw / 2))
            }
            val mh = 2.dp.toPx()
            drawRect(Amber, Offset(rx, (pad + h * reductionHeld - mh).coerceIn(pad, pad + h - mh)), Size(rw, mh))
        }
        val ty = pad + h * (1 - value.coerceIn(0f, 1f))
        val tw = size.width.coerceAtMost(44.dp.toPx())
        val th = 18.dp.toPx()
        drawRoundRect(
            Color(0xFFD7DAE0), Offset((size.width - tw) / 2, ty - th / 2), Size(tw, th), CornerRadius(4.dp.toPx()),
        )
        drawLine(color, Offset((size.width - tw) / 2 + 4.dp.toPx(), ty), Offset((size.width + tw) / 2 - 4.dp.toPx(), ty), 3.dp.toPx())
    }
}

/** Réglage de panoramique horizontal (-1 = gauche, 1 = droite), aimanté au centre. */
@Composable
fun PanBar(value: Float, modifier: Modifier = Modifier, onChange: (Float) -> Unit) {
    val change by rememberUpdatedState(onChange)
    Canvas(
        modifier.height(26.dp).fillMaxWidth().pointerInput(Unit) {
            val pad = 8.dp.toPx()
            fun set(x: Float) {
                val v = ((x - pad) / (size.width - 2 * pad) * 2f - 1f).coerceIn(-1f, 1f)
                change(if (kotlin.math.abs(v) < 0.12f) 0f else v)
            }
            awaitEachGesture {
                val down = awaitFirstDown()
                down.consume()
                set(down.position.x)
                drag(down.id) {
                    set(it.position.x)
                    it.consume()
                }
            }
        }
    ) {
        val pad = 8.dp.toPx()
        val w = size.width - 2 * pad
        val cy = size.height / 2
        val cx = size.width / 2
        val x = pad + w * (value.coerceIn(-1f, 1f) + 1f) / 2f
        drawLine(Color.Black, Offset(pad, cy), Offset(pad + w, cy), 6.dp.toPx(), StrokeCap.Round)
        if (value != 0f) drawLine(Cyan, Offset(cx, cy), Offset(x, cy), 6.dp.toPx(), StrokeCap.Round)
        drawLine(TextDim, Offset(cx, cy - 7.dp.toPx()), Offset(cx, cy + 7.dp.toPx()), 1.dp.toPx())
        drawCircle(Color(0xFFD7DAE0), 7.dp.toPx(), Offset(x, cy))
    }
}

/** Gros bouton rond d'une piste, entouré d'un anneau de progression de la boucle. */
@Composable
fun LoopButton(
    color: Color,
    lit: Boolean,
    progress: Float,
    spinning: Boolean,
    size: Dp,
    onPress: () -> Unit,
    content: @Composable BoxScope.() -> Unit,
) {
    val press by rememberUpdatedState(onPress)
    Box(Modifier.padding(2.dp).onPress { press() }, contentAlignment = Alignment.Center) {
        Canvas(Modifier.height(size).fillMaxWidth()) {
            val d = minOf(this.size.width, this.size.height)
            val stroke = d * 0.09f
            val c = Offset(this.size.width / 2, this.size.height / 2)
            val ringR = d / 2 - stroke / 2
            drawCircle(PanelHi, ringR, c, style = Stroke(stroke))
            val tl = Offset(c.x - ringR, c.y - ringR)
            val arc = Size(ringR * 2, ringR * 2)
            if (spinning) {
                drawArc(color, progress * 360f - 90f, 90f, false, tl, arc, style = Stroke(stroke, cap = StrokeCap.Round))
            } else if (progress > 0f) {
                drawArc(color, -90f, progress * 360f, false, tl, arc, style = Stroke(stroke, cap = StrokeCap.Round))
            }
            drawCircle(if (lit) color else color.copy(alpha = 0.18f), d / 2 - stroke * 1.7f, c)
        }
        content()
    }
}
