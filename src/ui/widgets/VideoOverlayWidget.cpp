#include "ui/widgets/VideoOverlayWidget.hpp"

#include "ui/models/UndoCommands.hpp"

#include <QFocusEvent>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>
#include <sstream>

namespace aegicut::ui {

namespace {

constexpr double kHandleRadius = 7.0;
constexpr double kScaleArmPx = 92.0;
constexpr double kRotRingRadius = 74.0;
constexpr double kRot3DArmPx = 76.0;

double distSq(const QPointF& a, const QPointF& b) noexcept {
    const double dx = a.x() - b.x();
    const double dy = a.y() - b.y();
    return dx * dx + dy * dy;
}

double pointToSegmentDist(const QPointF& p, const QPointF& a, const QPointF& b) noexcept {
    const double vx = b.x() - a.x();
    const double vy = b.y() - a.y();
    const double lenSq = vx * vx + vy * vy;
    if (lenSq <= 1e-6) {
        return std::sqrt(distSq(p, a));
    }
    const double t = std::clamp(((p.x() - a.x()) * vx + (p.y() - a.y()) * vy) / lenSq, 0.0, 1.0);
    const QPointF proj(a.x() + t * vx, a.y() + t * vy);
    return std::sqrt(distSq(p, proj));
}

core::AssColor toAssColor(const QColor& c) noexcept {
    core::AssColor out;
    out.r = static_cast<uint8_t>(std::clamp(c.red(), 0, 255));
    out.g = static_cast<uint8_t>(std::clamp(c.green(), 0, 255));
    out.b = static_cast<uint8_t>(std::clamp(c.blue(), 0, 255));
    out.a = 0;
    return out;
}

bool parseVectorDrawing(std::string_view rawVal, std::vector<VideoOverlayWidget::VectorClipNode>& outNodes) {
    outNodes.clear();
    if (rawVal.empty()) {
        return false;
    }
    std::string inner(rawVal);
    if (inner.front() == '(' && inner.back() == ')') {
        inner = inner.substr(1, inner.size() - 2);
    }
    // Skip optional scale prefix like "1,m ..." or "2, m ..."
    if (const size_t comma = inner.find(','); comma != std::string::npos) {
        const std::string after = inner.substr(comma + 1);
        if (after.find('m') != std::string::npos || after.find('M') != std::string::npos) {
            inner = after;
        }
    }
    // Must contain drawing move command 'm'
    if (inner.find('m') == std::string::npos && inner.find('M') == std::string::npos) {
        return false;
    }
    std::istringstream iss(inner);
    std::string tok;
    char curCmd = 'm';
    while (iss >> tok) {
        if (tok.size() == 1 && (tok[0] == 'm' || tok[0] == 'M' || tok[0] == 'l' || tok[0] == 'L' || tok[0] == 'b' || tok[0] == 'B' || tok[0] == 'n' || tok[0] == 's' || tok[0] == 'p' || tok[0] == 'c')) {
            curCmd = static_cast<char>(std::tolower(static_cast<unsigned char>(tok[0])));
            continue;
        }
        char* endPtr = nullptr;
        const double x = std::strtod(tok.c_str(), &endPtr);
        if (endPtr == tok.c_str()) {
            continue;
        }
        std::string tokY;
        if (!(iss >> tokY)) {
            break;
        }
        char* endPtrY = nullptr;
        const double y = std::strtod(tokY.c_str(), &endPtrY);
        if (endPtrY == tokY.c_str()) {
            break;
        }
        const char storedCmd = (curCmd == 'b') ? 'b' : ((curCmd == 'm') ? 'm' : 'l');
        outNodes.push_back(VideoOverlayWidget::VectorClipNode{storedCmd, x, y});
        if (curCmd == 'm') {
            curCmd = 'l';
        }
    }
    return !outNodes.empty();
}

QString formatCoord(double v) {
    return QString::number(std::llround(v));
}

} // namespace

VideoOverlayWidget::VideoOverlayWidget(QWidget* parent)
    : QWidget(parent) {
    setAttribute(Qt::WA_TranslucentBackground, true);
    setMouseTracking(true);
    updateMouseTransparency();
}

void VideoOverlayWidget::bindDocument(SubtitleTableModel* model, QUndoStack* undoStack) {
    m_model = model;
    m_undoStack = undoStack;
    if (m_model) {
        connect(m_model, &SubtitleTableModel::eventModified, this, [this](int row) {
            if (row == activeRow()) {
                update();
            }
        });
        connect(m_model, &SubtitleTableModel::documentReset, this, [this]() {
            update();
        });
    }
    update();
}

void VideoOverlayWidget::setSelectionModel(SubtitleSelectionModel* selectionModel) {
    if (m_selectionModel == selectionModel) {
        return;
    }
    if (m_selectionModel) {
        disconnect(m_selectionModel, nullptr, this, nullptr);
    }
    m_selectionModel = selectionModel;
    if (m_selectionModel) {
        connect(m_selectionModel, &SubtitleSelectionModel::selectionChanged, this,
                [this](const std::set<int>&, int) { onSelectionChanged(); });
    }
    onSelectionChanged();
}

void VideoOverlayWidget::onSelectionChanged() {
    if (m_dragHandle != DragHandle::None && m_dragModified) {
        commitDragUndo(QStringLiteral("Visual Typesetting Edit"));
    }
    m_dragHandle = DragHandle::None;
    m_dragThresholdCrossed = false;
    m_dragModified = false;
    m_dragOriginals.clear();
    m_dragOrigAnchors.clear();
    if (m_mode == VisualToolMode::VectorClip) {
        loadVectorClipFromActiveLine();
    }
    update();
}

void VideoOverlayWidget::setActiveRow(int row) {
    if (m_selectionModel) {
        m_selectionModel->selectRow(row);
    } else {
        onSelectionChanged();
    }
}

void VideoOverlayWidget::setSelectedRows(const std::vector<int>& rows, int primaryRow) {
    if (m_selectionModel) {
        std::set<int> rowSet(rows.begin(), rows.end());
        if (rowSet.empty() && primaryRow < 0) {
            m_selectionModel->clearSelection();
        } else {
            m_selectionModel->setSelection(rowSet, primaryRow);
        }
    } else {
        onSelectionChanged();
    }
}

void VideoOverlayWidget::setToolMode(VisualToolMode mode) {
    if (m_mode == mode) {
        return;
    }
    if (m_dragHandle != DragHandle::None && m_dragModified) {
        commitDragUndo(QStringLiteral("Visual Typesetting Edit"));
    }
    m_mode = mode;
    m_dragHandle = DragHandle::None;
    m_hoverHandle = DragHandle::None;
    m_dragThresholdCrossed = false;
    m_dragModified = false;
    m_dragOriginals.clear();
    m_dragOrigAnchors.clear();
    m_cachedEyedropperFrame = QImage();
    if (m_mode == VisualToolMode::VectorClip) {
        loadVectorClipFromActiveLine();
    }
    updateMouseTransparency();
    setCursor(m_handPanOverride ? Qt::OpenHandCursor
                                : (m_mode == VisualToolMode::Off ? Qt::ArrowCursor : Qt::CrossCursor));
    update();
}

void VideoOverlayWidget::setVectorClipSubTool(VectorClipSubTool subTool) {
    if (m_vectorClipSubTool == subTool) {
        return;
    }
    m_vectorClipSubTool = subTool;
    emit vectorClipSubToolChanged(subTool);
    update();
}

void VideoOverlayWidget::setHandPanOverride(bool active) {
    if (m_handPanOverride == active) {
        return;
    }
    m_handPanOverride = active;
    if (m_handPanOverride) {
        setCursor(Qt::OpenHandCursor);
    } else {
        setCursor(m_mode == VisualToolMode::Off ? Qt::ArrowCursor : cursorForHandle(m_hoverHandle));
    }
}

void VideoOverlayWidget::setSafeMarginsVisible(bool visible) {
    if (m_showSafeMargins != visible) {
        m_showSafeMargins = visible;
        update();
    }
}

void VideoOverlayWidget::setEyedropperChannel(int channel) {
    m_eyedropperChannel = channel;
}

void VideoOverlayWidget::setVideoResolution(int width, int height) {
    if (width > 0 && height > 0) {
        m_videoW = width;
        m_videoH = height;
        update();
    }
}

void VideoOverlayWidget::setScriptResolution(int playResX, int playResY) {
    if (playResX > 0 && playResY > 0) {
        m_playResX = playResX;
        m_playResY = playResY;
        update();
    }
}

void VideoOverlayWidget::setZoomFactor(double linearZoom) {
    m_zoomFactor = std::clamp(linearZoom, 0.25, 8.0);
    update();
}

void VideoOverlayWidget::setPixelSampler(std::function<QColor(const QPoint&)> sampler) {
    m_pixelSampler = std::move(sampler);
}

void VideoOverlayWidget::setFrameGrabber(std::function<QImage()> grabber) {
    m_frameGrabber = std::move(grabber);
    m_cachedEyedropperFrame = QImage();
}

void VideoOverlayWidget::cancelActiveDrag() {
    revertActiveDrag();
}

QColor VideoOverlayWidget::samplePixelAt(const QPoint& pos) {
    if (!videoRect().contains(QPointF(pos))) {
        return QColor();
    }
    if (m_frameGrabber) {
        if (m_cachedEyedropperFrame.isNull()) {
            m_cachedEyedropperFrame = m_frameGrabber();
        }
        if (!m_cachedEyedropperFrame.isNull()) {
            const qreal dpr = devicePixelRatioF();
            const int px = std::clamp(
                static_cast<int>(std::lround(static_cast<double>(pos.x()) * dpr)),
                0, m_cachedEyedropperFrame.width() - 1
            );
            const int py = std::clamp(
                static_cast<int>(std::lround(static_cast<double>(pos.y()) * dpr)),
                0, m_cachedEyedropperFrame.height() - 1
            );
            return m_cachedEyedropperFrame.pixelColor(px, py);
        }
        return QColor();
    }
    return m_pixelSampler ? m_pixelSampler(pos) : QColor();
}

int VideoOverlayWidget::hitTestVectorNode(const QPointF& pos) const {
    const double hitSq = (kHandleRadius + 6.0) * (kHandleRadius + 6.0);
    for (int i = static_cast<int>(m_vectorNodes.size()) - 1; i >= 0; --i) {
        const auto& n = m_vectorNodes[static_cast<size_t>(i)];
        if (distSq(pos, scriptToWidget(n.x, n.y)) <= hitSq) {
            return i;
        }
    }
    return -1;
}

int VideoOverlayWidget::hitTestVectorSegment(const QPointF& pos, double maxDistPx) const {
    if (m_vectorNodes.size() < 2) {
        return -1;
    }
    double bestDist = maxDistPx;
    int bestIdx = -1;
    const size_t n = m_vectorNodes.size();
    for (size_t i = 0; i < n; ++i) {
        const size_t next = (i + 1) % n;
        const QPointF a = scriptToWidget(m_vectorNodes[i].x, m_vectorNodes[i].y);
        const QPointF b = scriptToWidget(m_vectorNodes[next].x, m_vectorNodes[next].y);
        const double d = pointToSegmentDist(pos, a, b);
        if (d < bestDist) {
            bestDist = d;
            bestIdx = static_cast<int>(i);
        }
    }
    return bestIdx;
}

VideoOverlayWidget::DragHandle VideoOverlayWidget::hitTestHandle(const QPointF& pos, const core::AssEvent& ev) const {
    const auto rt = ev.richText();
    const auto* st = m_model ? m_model->document().findStyle(ev.style) : nullptr;
    const QPointF origAnchor = resolveAnchorScript(ev);
    const double hitSq = (kHandleRadius + 8.0) * (kHandleRadius + 8.0);

    if (m_mode == VisualToolMode::PositionMove) {
        if (const auto mv = rt.move()) {
            const QPointF p1 = scriptToWidget(mv->x1, mv->y1);
            const QPointF p2 = scriptToWidget(mv->x2, mv->y2);
            const double d1 = distSq(pos, p1);
            const double d2 = distSq(pos, p2);
            if (d2 <= hitSq && d2 <= d1) return DragHandle::MoveEnd;
            if (d1 <= hitSq) return DragHandle::MoveStart;
            return DragHandle::None;
        }
        const QPointF anchorW = scriptToWidget(origAnchor.x(), origAnchor.y());
        const double posHitSq = 24.0 * 24.0;
        return (distSq(pos, anchorW) <= posHitSq) ? DragHandle::PosMain : DragHandle::None;
    }
    if (m_mode == VisualToolMode::Scale) {
        const double sx = rt.scaleX().value_or(st ? st->scaleX : 100.0);
        const double sy = rt.scaleY().value_or(st ? st->scaleY : 100.0);
        const QPointF anchorW = scriptToWidget(origAnchor.x(), origAnchor.y());
        const double armX = std::clamp((sx / 100.0) * kScaleArmPx, 24.0, 260.0);
        const double armY = std::clamp((sy / 100.0) * kScaleArmPx, 24.0, 260.0);
        const QPointF hx(anchorW.x() + armX, anchorW.y());
        const QPointF hy(anchorW.x(), anchorW.y() - armY);
        const QPointF hCorner(anchorW.x() + armX, anchorW.y() - armY);
        if (distSq(pos, hCorner) <= hitSq) return DragHandle::ScaleUniform;
        if (distSq(pos, hx) <= hitSq) return DragHandle::ScaleX;
        if (distSq(pos, hy) <= hitSq) return DragHandle::ScaleY;
        return DragHandle::None;
    }
    if (m_mode == VisualToolMode::RotateOrigin) {
        const QPointF pivotS = resolvePivotScript(ev, origAnchor);
        const QPointF pivotW = scriptToWidget(pivotS.x(), pivotS.y());
        if (distSq(pos, pivotW) <= hitSq) {
            return DragHandle::OriginPivot;
        }
        const double dist = std::sqrt(distSq(pos, pivotW));
        if (std::abs(dist - kRotRingRadius) <= 18.0) {
            return DragHandle::RotateRing;
        }
        return DragHandle::None;
    }
    if (m_mode == VisualToolMode::Rotate3D) {
        const QPointF pivotS = resolvePivotScript(ev, origAnchor);
        const QPointF pivotW = scriptToWidget(pivotS.x(), pivotS.y());
        const QPointF hx(pivotW.x() + kRot3DArmPx, pivotW.y());
        const QPointF hy(pivotW.x(), pivotW.y() - kRot3DArmPx);
        if (distSq(pos, pivotW) <= hitSq) return DragHandle::Rotate3DBoth;
        if (distSq(pos, hx) <= hitSq) return DragHandle::Rotate3DY;
        if (distSq(pos, hy) <= hitSq) return DragHandle::Rotate3DX;
        const double dist = std::sqrt(distSq(pos, pivotW));
        if (dist <= kRot3DArmPx + 14.0) return DragHandle::Rotate3DBoth;
        return DragHandle::None;
    }
    if (m_mode == VisualToolMode::RectClip) {
        const auto clip = rt.rectClip();
        const double x1 = clip ? clip->x1 : (static_cast<double>(m_playResX) * 0.15);
        const double y1 = clip ? clip->y1 : (static_cast<double>(m_playResY) * 0.15);
        const double x2 = clip ? clip->x2 : (static_cast<double>(m_playResX) * 0.85);
        const double y2 = clip ? clip->y2 : (static_cast<double>(m_playResY) * 0.85);
        const QRectF cRect(scriptToWidget(x1, y1), scriptToWidget(x2, y2));
        if (distSq(pos, cRect.topLeft()) <= hitSq) return DragHandle::ClipTL;
        if (distSq(pos, cRect.topRight()) <= hitSq) return DragHandle::ClipTR;
        if (distSq(pos, cRect.bottomLeft()) <= hitSq) return DragHandle::ClipBL;
        if (distSq(pos, cRect.bottomRight()) <= hitSq) return DragHandle::ClipBR;
        return videoRect().contains(pos) ? DragHandle::ClipNewRect : DragHandle::None;
    }
    if (m_mode == VisualToolMode::VectorClip) {
        if (m_vectorClipSubTool == VectorClipSubTool::Freehand) {
            return videoRect().contains(pos) ? DragHandle::VectorFreehand : DragHandle::None;
        }
        if (hitTestVectorNode(pos) >= 0) {
            return DragHandle::VectorNode;
        }
        return videoRect().contains(pos) ? DragHandle::VectorNode : DragHandle::None;
    }
    return DragHandle::None;
}

Qt::CursorShape VideoOverlayWidget::cursorForHandle(DragHandle h) const noexcept {
    switch (h) {
        case DragHandle::PosMain:
        case DragHandle::MoveStart:
        case DragHandle::MoveEnd:
        case DragHandle::OriginPivot:
        case DragHandle::VectorNode:
            return Qt::OpenHandCursor;
        case DragHandle::ScaleX:
        case DragHandle::Rotate3DY:
            return Qt::SizeHorCursor;
        case DragHandle::ScaleY:
        case DragHandle::Rotate3DX:
            return Qt::SizeVerCursor;
        case DragHandle::Rotate3DBoth:
            return Qt::SizeAllCursor;
        case DragHandle::ScaleUniform:
        case DragHandle::ClipTR:
        case DragHandle::ClipBL:
            return Qt::SizeBDiagCursor;
        case DragHandle::ClipTL:
        case DragHandle::ClipBR:
            return Qt::SizeFDiagCursor;
        case DragHandle::RotateRing:
            return Qt::PointingHandCursor;
        case DragHandle::ClipNewRect:
        case DragHandle::VectorFreehand:
            return Qt::CrossCursor;
        case DragHandle::None:
        default:
            return (m_mode == VisualToolMode::Off) ? Qt::ArrowCursor : Qt::CrossCursor;
    }
}

void VideoOverlayWidget::updateMouseTransparency() {
    setAttribute(Qt::WA_TransparentForMouseEvents, m_mode == VisualToolMode::Off);
}

void VideoOverlayWidget::setPanOffset(double panX, double panY) {
    m_panX = std::clamp(panX, -1.0, 1.0);
    m_panY = std::clamp(panY, -1.0, 1.0);
    update();
}

QRectF VideoOverlayWidget::videoRect() const noexcept {
    const double vw = static_cast<double>(std::max(1, width()));
    const double vh = static_cast<double>(std::max(1, height()));
    const double aspect = static_cast<double>(std::max(1, m_videoW)) / static_cast<double>(std::max(1, m_videoH));

    double fitW = vw;
    double fitH = vw / aspect;
    if (fitH > vh) {
        fitH = vh;
        fitW = vh * aspect;
    }

    const double scaledW = fitW * m_zoomFactor;
    const double scaledH = fitH * m_zoomFactor;
    const double offX = scaledW * m_panX;
    const double offY = scaledH * m_panY;
    return QRectF((vw - scaledW) * 0.5 + offX, (vh - scaledH) * 0.5 + offY, scaledW, scaledH);
}

QPointF VideoOverlayWidget::scriptToWidget(double sx, double sy) const noexcept {
    const QRectF vr = videoRect();
    const double rx = static_cast<double>(std::max(1, m_playResX));
    const double ry = static_cast<double>(std::max(1, m_playResY));
    return QPointF(vr.left() + (sx / rx) * vr.width(), vr.top() + (sy / ry) * vr.height());
}

QPointF VideoOverlayWidget::widgetToScript(const QPointF& wp) const noexcept {
    const QRectF vr = videoRect();
    const double rx = static_cast<double>(std::max(1, m_playResX));
    const double ry = static_cast<double>(std::max(1, m_playResY));
    const double sx = ((wp.x() - vr.left()) / std::max(1.0, vr.width())) * rx;
    const double sy = ((wp.y() - vr.top()) / std::max(1.0, vr.height())) * ry;
    return QPointF(sx, sy);
}

QPointF VideoOverlayWidget::resolveAnchorScript(const core::AssEvent& ev) const {
    const auto rt = ev.richText();
    if (const auto mv = rt.move()) {
        return QPointF(mv->x1, mv->y1);
    }
    if (const auto p = rt.pos()) {
        return QPointF(p->first, p->second);
    }
    const auto* st = m_model ? m_model->document().findStyle(ev.style) : nullptr;
    const int an = rt.alignment().value_or(st ? st->alignment : 2);
    const int ml = ev.marginL > 0 ? ev.marginL : (st ? st->marginL : 10);
    const int mr = ev.marginR > 0 ? ev.marginR : (st ? st->marginR : 10);
    const int mv = ev.marginV > 0 ? ev.marginV : (st ? st->marginV : 10);
    const auto [ax, ay] = core::defaultAnchorPosition(an, m_playResX, m_playResY, ml, mr, mv);
    return QPointF(ax, ay);
}

QPointF VideoOverlayWidget::resolvePivotScript(const core::AssEvent& ev, const QPointF& anchor) const {
    if (const auto org = ev.richText().origin()) {
        return QPointF(org->first, org->second);
    }
    return anchor;
}

void VideoOverlayWidget::applyLiveBatchMutation(const std::map<int, core::AssEvent>& updatedRows) {
    if (!m_model || updatedRows.empty()) {
        return;
    }
    for (const auto& [row, ev] : updatedRows) {
        m_model->replaceEvent(row, ev);
    }
    m_dragModified = true;
    update();
}

void VideoOverlayWidget::revertActiveDrag() {
    if (m_dragModified && m_model && !m_dragOriginals.empty()) {
        for (const auto& [row, orig] : m_dragOriginals) {
            m_model->replaceEvent(row, orig);
        }
    }
    m_dragHandle = DragHandle::None;
    m_dragThresholdCrossed = false;
    m_dragModified = false;
    m_dragOriginals.clear();
    m_dragOrigAnchors.clear();
    setCursor(cursorForHandle(m_hoverHandle));
    update();
}

void VideoOverlayWidget::commitDragUndo(const QString& description) {
    if (!m_model || !m_undoStack || !m_dragModified || m_dragOriginals.empty()) {
        m_dragModified = false;
        m_dragOriginals.clear();
        m_dragOrigAnchors.clear();
        return;
    }
    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(m_dragOriginals.size());
    for (const auto& [row, orig] : m_dragOriginals) {
        const auto* finalEv = m_model->eventAt(row);
        if (finalEv && finalEv->text != orig.text) {
            changes.push_back(BatchEditEventsCommand::RowChange{row, orig, *finalEv});
        }
    }
    m_dragModified = false;
    m_dragOriginals.clear();
    m_dragOrigAnchors.clear();
    if (changes.empty()) {
        return;
    }
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(m_model, ch.row, std::move(ch.before), std::move(ch.after), description));
    } else {
        const size_t count = changes.size();
        m_undoStack->push(new BatchEditEventsCommand(
            m_model,
            std::move(changes),
            QStringLiteral("%1 (%2 clips)").arg(description).arg(count)
        ));
    }
}

void VideoOverlayWidget::togglePosMoveOnActiveLine() {
    if (!m_model || !m_undoStack || activeRow() < 0) return;
    const auto* cur = m_model->eventAt(activeRow());
    if (!cur) return;

    core::AssEvent updated = *cur;
    auto rt = updated.richText();
    if (const auto mv = rt.move()) {
        rt.clearMove();
        rt.setPos(mv->x1, mv->y1);
        updated.text = rt.serialize();
        m_undoStack->push(new EditEventCommand(m_model, activeRow(), *cur, updated, QStringLiteral("Convert \\move to \\pos")));
        emit statusMessage(QStringLiteral("Converted \\move to static \\pos"));
    } else {
        const QPointF anchor = resolveAnchorScript(*cur);
        core::AssMove newMove;
        newMove.x1 = anchor.x();
        newMove.y1 = anchor.y();
        newMove.x2 = std::min(static_cast<double>(m_playResX - 20), anchor.x() + 140.0);
        newMove.y2 = anchor.y();
        rt.setMove(newMove);
        updated.text = rt.serialize();
        m_undoStack->push(new EditEventCommand(m_model, activeRow(), *cur, updated, QStringLiteral("Convert \\pos to \\move")));
        emit statusMessage(QStringLiteral("Converted \\pos to animated \\move path — drag blue Start & amber End handles"));
    }
    update();
}

void VideoOverlayWidget::toggleClipInverseOnActiveLine() {
    if (!m_model || !m_undoStack || activeRow() < 0) return;
    const auto* cur = m_model->eventAt(activeRow());
    if (!cur) return;
    core::AssEvent updated = *cur;
    auto rt = updated.richText();
    const auto clip = rt.rectClip();
    if (!clip) {
        const double w = static_cast<double>(m_playResX);
        const double h = static_cast<double>(m_playResY);
        rt.setRectClip(w * 0.2, h * 0.2, w * 0.8, h * 0.8, true);
    } else {
        rt.setRectClip(clip->x1, clip->y1, clip->x2, clip->y2, !clip->inverse);
    }
    updated.text = rt.serialize();
    m_undoStack->push(new EditEventCommand(m_model, activeRow(), *cur, updated, QStringLiteral("Toggle \\clip / \\iclip")));
    update();
}

void VideoOverlayWidget::clearClipOnActiveLine() {
    if (!m_model || !m_undoStack || activeRow() < 0) return;
    const auto* cur = m_model->eventAt(activeRow());
    if (!cur) return;
    core::AssEvent updated = *cur;
    auto rt = updated.richText();
    rt.clearRectClip();
    updated.text = rt.serialize();
    if (updated.text != cur->text) {
        m_undoStack->push(new EditEventCommand(m_model, activeRow(), *cur, updated, QStringLiteral("Clear \\clip")));
        update();
    }
}

void VideoOverlayWidget::nudgeActivePosition(double dxScript, double dyScript) {
    if (!m_model || !m_undoStack) return;
    std::vector<int> targets = selectedRows();
    if (targets.empty() && activeRow() >= 0) targets.push_back(activeRow());
    if (targets.empty()) return;

    std::vector<BatchEditEventsCommand::RowChange> changes;
    changes.reserve(targets.size());
    for (const int r : targets) {
        const auto* cur = m_model->eventAt(r);
        if (!cur) continue;
        core::AssEvent updated = *cur;
        auto rt = updated.richText();
        if (auto mv = rt.move()) {
            mv->x1 += dxScript; mv->y1 += dyScript;
            mv->x2 += dxScript; mv->y2 += dyScript;
            rt.setMove(*mv);
        } else {
            const QPointF anchor = resolveAnchorScript(*cur);
            rt.setPos(anchor.x() + dxScript, anchor.y() + dyScript);
        }
        updated.text = rt.serialize();
        if (updated.text != cur->text) {
            changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
        }
    }
    if (changes.empty()) return;
    if (changes.size() == 1) {
        auto& ch = changes.front();
        m_undoStack->push(new EditEventCommand(
            m_model, ch.row, std::move(ch.before), std::move(ch.after),
            QStringLiteral("Nudge Subtitle Position"), EditMergeGroup::Pos
        ));
    } else {
        m_undoStack->push(new BatchEditEventsCommand(
            m_model, std::move(changes),
            QStringLiteral("Nudge Subtitle Position (%1 clips)").arg(targets.size()),
            EditMergeGroup::Pos
        ));
    }
    update();
}

void VideoOverlayWidget::setVectorClipInverse(bool inverse) {
    if (m_vectorClipInverse == inverse) {
        return;
    }
    m_vectorClipInverse = inverse;
    if (!m_vectorNodes.empty()) {
        applyVectorClipToActiveLine(QStringLiteral("Toggle Vector \\clip / \\iclip"));
    }
    update();
}

void VideoOverlayWidget::setVectorClipNodes(std::vector<VectorClipNode> nodes) {
    m_vectorNodes = std::move(nodes);
    if (!m_vectorNodes.empty()) {
        m_vectorNodes[0].cmd = 'm';
    }
    update();
}

bool VideoOverlayWidget::loadVectorClipFromActiveLine() {
    m_vectorNodes.clear();
    if (!m_model || activeRow() < 0) {
        return false;
    }
    const auto* ev = m_model->eventAt(activeRow());
    if (!ev) {
        return false;
    }
    const auto rt = ev->richText();
    if (const auto iclip = rt.findTagValue("iclip")) {
        if (parseVectorDrawing(*iclip, m_vectorNodes)) {
            m_vectorClipInverse = true;
            return true;
        }
    }
    if (const auto clip = rt.findTagValue("clip")) {
        if (parseVectorDrawing(*clip, m_vectorNodes)) {
            m_vectorClipInverse = false;
            return true;
        }
    }
    return false;
}

QString VideoOverlayWidget::serializeVectorClip() const {
    if (m_vectorNodes.empty()) {
        return {};
    }
    QString body;
    char prevCmd = 0;
    size_t i = 0;
    while (i < m_vectorNodes.size()) {
        const auto& n = m_vectorNodes[i];
        const char cmd = (i == 0) ? 'm' : n.cmd;
        if (cmd == 'b' && i + 2 < m_vectorNodes.size()) {
            if (!body.isEmpty()) body += QLatin1Char(' ');
            body += QStringLiteral("b %1 %2 %3 %4 %5 %6")
                        .arg(formatCoord(m_vectorNodes[i].x),
                             formatCoord(m_vectorNodes[i].y),
                             formatCoord(m_vectorNodes[i + 1].x),
                             formatCoord(m_vectorNodes[i + 1].y),
                             formatCoord(m_vectorNodes[i + 2].x),
                             formatCoord(m_vectorNodes[i + 2].y));
            prevCmd = 'b';
            i += 3;
            continue;
        }
        const char outCmd = (cmd == 'b') ? 'l' : cmd;
        if (!body.isEmpty()) body += QLatin1Char(' ');
        if (outCmd != prevCmd || outCmd == 'm') {
            body += QLatin1Char(outCmd);
            body += QLatin1Char(' ');
            prevCmd = outCmd;
        }
        body += QStringLiteral("%1 %2").arg(formatCoord(n.x), formatCoord(n.y));
        ++i;
    }
    return QStringLiteral("%1(%2)").arg(m_vectorClipInverse ? QStringLiteral("\\iclip") : QStringLiteral("\\clip"), body);
}

void VideoOverlayWidget::writeVectorClipToEvent(core::AssEvent& ev) const {
    auto rt = ev.richText();
    rt.removeTag("clip");
    rt.removeTag("iclip");
    if (!m_vectorNodes.empty()) {
        const QString serialized = serializeVectorClip();
        // serialized starts with "\clip(" or "\iclip("
        const qsizetype parenIdx = serialized.indexOf(QLatin1Char('('));
        if (parenIdx > 0) {
            const QString tagName = serialized.mid(1, parenIdx - 1);
            const QString tagVal = serialized.mid(parenIdx);
            rt.setTag(tagName.toStdString(), tagVal.toStdString());
        }
    }
    ev.text = rt.serialize();
}

void VideoOverlayWidget::applyVectorClipToActiveLine(const QString& description) {
    if (!m_model || activeRow() < 0) {
        return;
    }
    const auto* cur = m_model->eventAt(activeRow());
    if (!cur) {
        return;
    }
    core::AssEvent updated = *cur;
    writeVectorClipToEvent(updated);
    if (updated.text == cur->text) {
        return;
    }
    if (m_undoStack) {
        m_undoStack->push(new EditEventCommand(m_model, activeRow(), *cur, updated, description));
    } else {
        m_model->replaceEvent(activeRow(), updated);
    }
    update();
}

void VideoOverlayWidget::clearVectorClipNodes() {
    m_vectorNodes.clear();
    applyVectorClipToActiveLine(QStringLiteral("Clear Vector Clip"));
}

void VideoOverlayWidget::paintEvent(QPaintEvent* /*event*/) {
    if (m_mode == VisualToolMode::Off && !m_showSafeMargins) {
        return;
    }

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    const QRectF vr = videoRect();

    // Broadcast Safe Margins (90% Action Safe / 80% Title Safe)
    if (m_showSafeMargins) {
        p.setBrush(Qt::NoBrush);
        const QRectF actionSafe(
            vr.left() + vr.width() * 0.05, vr.top() + vr.height() * 0.05,
            vr.width() * 0.90, vr.height() * 0.90
        );
        const QRectF titleSafe(
            vr.left() + vr.width() * 0.10, vr.top() + vr.height() * 0.10,
            vr.width() * 0.80, vr.height() * 0.80
        );
        p.setPen(QPen(QColor(170, 178, 196, 95), 1.0, Qt::DashLine));
        p.drawRect(actionSafe);
        p.setPen(QPen(QColor(255, 178, 36, 110), 1.0, Qt::DotLine));
        p.drawRect(titleSafe);
    }

    if (m_mode == VisualToolMode::Off) {
        return;
    }

    const auto* ev = (m_model && activeRow() >= 0) ? m_model->eventAt(activeRow()) : nullptr;
    if (!ev && m_mode != VisualToolMode::Eyedropper) {
        return;
    }

    auto drawHandleSquare = [&](const QPointF& pt, const QColor& stroke, const QColor& fill) {
        p.setPen(QPen(stroke, 1.8));
        p.setBrush(fill);
        p.drawRect(QRectF(pt.x() - 5.5, pt.y() - 5.5, 11.0, 11.0));
    };

    if (m_mode == VisualToolMode::PositionMove && ev) {
        const auto rt = ev->richText();
        if (const auto mv = rt.move()) {
            const QPointF p1 = scriptToWidget(mv->x1, mv->y1);
            const QPointF p2 = scriptToWidget(mv->x2, mv->y2);
            p.setPen(QPen(QColor(255, 178, 36, 210), 1.6, Qt::DashLine));
            p.drawLine(p1, p2);
            drawHandleSquare(p1, QColor(90, 175, 255), QColor(22, 34, 52, 220));
            p.setPen(QPen(QColor(255, 178, 36), 1.8));
            p.setBrush(QColor(46, 36, 16, 220));
            p.drawEllipse(p2, 6.0, 6.0);
        } else {
            const QPointF anchor = resolveAnchorScript(*ev);
            const QPointF wp = scriptToWidget(anchor.x(), anchor.y());
            p.setPen(QPen(QColor(255, 178, 36, 190), 1.2));
            p.drawLine(QPointF(wp.x() - 18.0, wp.y()), QPointF(wp.x() + 18.0, wp.y()));
            p.drawLine(QPointF(wp.x(), wp.y() - 18.0), QPointF(wp.x(), wp.y() + 18.0));
            drawHandleSquare(wp, QColor(255, 178, 36), QColor(24, 26, 34, 210));
        }
    } else if (m_mode == VisualToolMode::Scale && ev) {
        const auto rt = ev->richText();
        const auto* st = m_model->document().findStyle(ev->style);
        const double sx = rt.scaleX().value_or(st ? st->scaleX : 100.0);
        const double sy = rt.scaleY().value_or(st ? st->scaleY : 100.0);
        const QPointF anchorW = scriptToWidget(resolveAnchorScript(*ev).x(), resolveAnchorScript(*ev).y());
        const double armX = std::clamp((sx / 100.0) * kScaleArmPx, 24.0, 260.0);
        const double armY = std::clamp((sy / 100.0) * kScaleArmPx, 24.0, 260.0);

        const QPointF hx(anchorW.x() + armX, anchorW.y());
        const QPointF hy(anchorW.x(), anchorW.y() - armY);
        const QPointF hCorner(anchorW.x() + armX, anchorW.y() - armY);

        p.setPen(QPen(QColor(96, 176, 255, 200), 1.5));
        p.drawLine(anchorW, hx);
        p.setPen(QPen(QColor(118, 218, 162, 200), 1.5));
        p.drawLine(anchorW, hy);
        p.setPen(QPen(QColor(255, 178, 36, 130), 1.0, Qt::DashLine));
        p.drawRect(QRectF(anchorW.x(), anchorW.y() - armY, armX, armY));

        drawHandleSquare(hx, QColor(96, 176, 255), QColor(22, 34, 52));
        drawHandleSquare(hy, QColor(118, 218, 162), QColor(22, 42, 32));
        drawHandleSquare(hCorner, QColor(255, 178, 36), QColor(48, 38, 16));
    } else if (m_mode == VisualToolMode::RotateOrigin && ev) {
        const auto rt = ev->richText();
        const auto* st = m_model->document().findStyle(ev->style);
        const double rotZ = rt.rotationZ().value_or(st ? st->angle : 0.0);
        const QPointF anchorS = resolveAnchorScript(*ev);
        const QPointF pivotS = resolvePivotScript(*ev, anchorS);
        const QPointF pivotW = scriptToWidget(pivotS.x(), pivotS.y());

        p.setPen(QPen(QColor(96, 176, 255, 180), 1.5, Qt::DashLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(pivotW, kRotRingRadius, kRotRingRadius);

        // ASS \frz is counter-clockwise in screen space
        const double rad = -rotZ * std::numbers::pi_v<double> / 180.0;
        const QPointF rayEnd(pivotW.x() + std::cos(rad) * kRotRingRadius, pivotW.y() + std::sin(rad) * kRotRingRadius);
        p.setPen(QPen(QColor(255, 178, 36), 1.8));
        p.drawLine(pivotW, rayEnd);
        p.setBrush(QColor(255, 178, 36));
        p.drawEllipse(rayEnd, 5.0, 5.0);

        // Draggable \org pivot triangle
        QPolygonF tri;
        tri << QPointF(pivotW.x(), pivotW.y() - 7.0)
            << QPointF(pivotW.x() + 7.0, pivotW.y() + 6.0)
            << QPointF(pivotW.x() - 7.0, pivotW.y() + 6.0);
        p.setPen(QPen(QColor(255, 255, 255), 1.3));
        p.setBrush(QColor(59, 142, 234, 220));
        p.drawPolygon(tri);
    } else if (m_mode == VisualToolMode::RectClip && ev) {
        const auto clip = ev->richText().rectClip();
        const double x1 = clip ? clip->x1 : (static_cast<double>(m_playResX) * 0.15);
        const double y1 = clip ? clip->y1 : (static_cast<double>(m_playResY) * 0.15);
        const double x2 = clip ? clip->x2 : (static_cast<double>(m_playResX) * 0.85);
        const double y2 = clip ? clip->y2 : (static_cast<double>(m_playResY) * 0.85);
        const bool inv = clip && clip->inverse;

        const QPointF tl = scriptToWidget(x1, y1);
        const QPointF br = scriptToWidget(x2, y2);
        const QRectF cRect(tl, br);

        // Aegisub-style shaded mask preview
        const QColor shade(0, 0, 0, 115);
        if (inv) {
            p.fillRect(cRect, shade);
        } else {
            p.fillRect(QRectF(vr.left(), vr.top(), vr.width(), std::max(0.0, cRect.top() - vr.top())), shade);
            p.fillRect(QRectF(vr.left(), cRect.bottom(), vr.width(), std::max(0.0, vr.bottom() - cRect.bottom())), shade);
            p.fillRect(QRectF(vr.left(), cRect.top(), std::max(0.0, cRect.left() - vr.left()), cRect.height()), shade);
            p.fillRect(QRectF(cRect.right(), cRect.top(), std::max(0.0, vr.right() - cRect.right()), cRect.height()), shade);
        }

        const QColor borderCol = inv ? QColor(240, 110, 120) : QColor(88, 196, 255);
        p.setPen(QPen(borderCol, 1.6));
        p.setBrush(Qt::NoBrush);
        p.drawRect(cRect);

        drawHandleSquare(cRect.topLeft(), borderCol, QColor(18, 22, 30));
        drawHandleSquare(cRect.topRight(), borderCol, QColor(18, 22, 30));
        drawHandleSquare(cRect.bottomLeft(), borderCol, QColor(18, 22, 30));
        drawHandleSquare(cRect.bottomRight(), borderCol, QColor(18, 22, 30));
    } else if (m_mode == VisualToolMode::Rotate3D && ev) {
        const auto rt = ev->richText();
        const double rx = rt.rotationX().value_or(0.0);
        const double ry = rt.rotationY().value_or(0.0);
        const QPointF anchorS = resolveAnchorScript(*ev);
        const QPointF pivotS = resolvePivotScript(*ev, anchorS);
        const QPointF pivotW = scriptToWidget(pivotS.x(), pivotS.y());

        const QPointF hx(pivotW.x() + kRot3DArmPx, pivotW.y());
        const QPointF hy(pivotW.x(), pivotW.y() - kRot3DArmPx);

        p.setPen(QPen(QColor(255, 178, 36, 95), 1.2, Qt::DotLine));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(pivotW, kRot3DArmPx, kRot3DArmPx);

        // Y-axis yaw (\fry) arm (horizontal drag)
        p.setPen(QPen(QColor(240, 110, 120, 220), 1.8));
        p.drawLine(pivotW, hx);
        drawHandleSquare(hx, QColor(240, 110, 120), QColor(42, 20, 24));

        // X-axis pitch (\frx) arm (vertical drag)
        p.setPen(QPen(QColor(118, 218, 162, 220), 1.8));
        p.drawLine(pivotW, hy);
        drawHandleSquare(hy, QColor(118, 218, 162), QColor(20, 42, 32));

        // Center 3D handle
        p.setPen(QPen(QColor(255, 255, 255), 1.4));
        p.setBrush(QColor(59, 142, 234, 220));
        p.drawEllipse(pivotW, 6.0, 6.0);

        // Angle readout near gizmo
        QFont gf = font();
        gf.setPointSizeF(8.0);
        p.setFont(gf);
        const QString lbl = QStringLiteral("\\frx%1  \\fry%2").arg(rx, 0, 'f', 1).arg(ry, 0, 'f', 1);
        p.setPen(QColor(232, 236, 244));
        p.drawText(QPointF(pivotW.x() + 12.0, pivotW.y() + 18.0), lbl);
    } else if (m_mode == VisualToolMode::VectorClip && ev) {
        const QColor borderCol = m_vectorClipInverse ? QColor(240, 110, 120) : QColor(88, 196, 255);
        if (!m_vectorNodes.empty()) {
            QPainterPath clipPath;
            size_t i = 0;
            while (i < m_vectorNodes.size()) {
                const auto& n = m_vectorNodes[i];
                const QPointF wp = scriptToWidget(n.x, n.y);
                if (i == 0 || n.cmd == 'm') {
                    clipPath.moveTo(wp);
                    ++i;
                } else if (n.cmd == 'b' && i + 2 < m_vectorNodes.size()) {
                    const QPointF c1 = scriptToWidget(m_vectorNodes[i].x, m_vectorNodes[i].y);
                    const QPointF c2 = scriptToWidget(m_vectorNodes[i + 1].x, m_vectorNodes[i + 1].y);
                    const QPointF end = scriptToWidget(m_vectorNodes[i + 2].x, m_vectorNodes[i + 2].y);
                    clipPath.cubicTo(c1, c2, end);
                    p.setPen(QPen(QColor(255, 178, 36, 120), 1.0, Qt::DashLine));
                    p.drawLine(c1, c2);
                    p.drawLine(c2, end);
                    i += 3;
                } else {
                    clipPath.lineTo(wp);
                    ++i;
                }
            }
            if (m_vectorNodes.size() >= 3) {
                clipPath.closeSubpath();
            }

            QPainterPath maskPath;
            if (m_vectorClipInverse) {
                maskPath = clipPath;
            } else {
                maskPath.addRect(vr);
                maskPath = maskPath.subtracted(clipPath);
            }
            p.fillPath(maskPath, QColor(0, 0, 0, 110));

            p.setPen(QPen(borderCol, 1.6));
            p.setBrush(Qt::NoBrush);
            p.drawPath(clipPath);

            for (size_t idx = 0; idx < m_vectorNodes.size(); ++idx) {
                const auto& n = m_vectorNodes[idx];
                const QPointF wp = scriptToWidget(n.x, n.y);
                if (n.cmd == 'b') {
                    p.setPen(QPen(QColor(255, 178, 36), 1.4));
                    p.setBrush(QColor(24, 26, 34, 220));
                    p.drawEllipse(wp, 4.0, 4.0);
                } else {
                    drawHandleSquare(wp, idx == 0 ? QColor(118, 218, 162) : borderCol, QColor(18, 22, 30));
                }
            }
        }
    }

    // Compact live coordinate / eyedropper / 3D / vector HUD near cursor
    if (m_hoverInside) {
        const QPointF sp = widgetToScript(m_hoverPos);
        QString hud;
        if (m_mode == VisualToolMode::Eyedropper) {
            hud = m_lastSampledColor.isValid()
                      ? QStringLiteral("Pick %1  (%2, %3)").arg(m_lastSampledColor.name().toUpper()).arg(std::lround(sp.x())).arg(std::lround(sp.y()))
                      : QStringLiteral("Click video to sample (%1, %2)").arg(std::lround(sp.x())).arg(std::lround(sp.y()));
        } else if (m_mode == VisualToolMode::Rotate3D && ev) {
            const auto rt = ev->richText();
            hud = QStringLiteral("\\frx%1  \\fry%2")
                      .arg(rt.rotationX().value_or(0.0), 0, 'f', 1)
                      .arg(rt.rotationY().value_or(0.0), 0, 'f', 1);
        } else if (m_mode == VisualToolMode::VectorClip) {
            const char* subName = "Drag";
            switch (m_vectorClipSubTool) {
                case VectorClipSubTool::Drag: subName = "Drag"; break;
                case VectorClipSubTool::Line: subName = "Line"; break;
                case VectorClipSubTool::Bicubic: subName = "Bicubic"; break;
                case VectorClipSubTool::Convert: subName = "Convert"; break;
                case VectorClipSubTool::Split: subName = "Split"; break;
                case VectorClipSubTool::Remove: subName = "Remove"; break;
                case VectorClipSubTool::Freehand: subName = "Freehand"; break;
                case VectorClipSubTool::Smooth: subName = "Smooth"; break;
            }
            hud = QStringLiteral("Vec[%1] %2, %3 (%4 pts)")
                      .arg(QString::fromLatin1(subName))
                      .arg(std::lround(sp.x()))
                      .arg(std::lround(sp.y()))
                      .arg(static_cast<int>(m_vectorNodes.size()));
        } else {
            hud = QStringLiteral("%1, %2").arg(std::lround(sp.x())).arg(std::lround(sp.y()));
        }
        QFont f = font();
        f.setPointSizeF(8.5);
        p.setFont(f);
        const QFontMetrics fm(f);
        const int tw = fm.horizontalAdvance(hud) + (m_mode == VisualToolMode::Eyedropper && m_lastSampledColor.isValid() ? 24 : 12);
        const QRectF box(
            std::min(m_hoverPos.x() + 14.0, static_cast<double>(width() - tw - 6)),
            std::max(6.0, m_hoverPos.y() - 24.0),
            static_cast<double>(tw),
            19.0
        );
        p.setPen(QColor(54, 60, 74));
        p.setBrush(QColor(16, 18, 23, 220));
        p.drawRect(box);
        if (m_mode == VisualToolMode::Eyedropper && m_lastSampledColor.isValid()) {
            p.fillRect(QRectF(box.left() + 4, box.top() + 4, 11, 11), m_lastSampledColor);
            p.setPen(QColor(232, 236, 244));
            p.drawText(box.adjusted(19, 0, -4, 0), Qt::AlignVCenter | Qt::AlignLeft, hud);
        } else {
            p.setPen(QColor(232, 236, 244));
            p.drawText(box, Qt::AlignCenter, hud);
        }
    }
}

void VideoOverlayWidget::mousePressEvent(QMouseEvent* event) {
    if (m_mode == VisualToolMode::Off || event->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(event);
        return;
    }

    const QPointF pos = event->position();
    m_hoverPos = pos;

    if (m_mode == VisualToolMode::Eyedropper) {
        m_cachedEyedropperFrame = QImage(); // refresh once on click for accuracy
        const QColor sampled = samplePixelAt(pos.toPoint());
        if (sampled.isValid()) {
            m_lastSampledColor = sampled;
            if (m_model && m_undoStack) {
                std::vector<int> targets = selectedRows();
                if (targets.empty() && activeRow() >= 0) targets.push_back(activeRow());
                std::vector<BatchEditEventsCommand::RowChange> changes;
                changes.reserve(targets.size());
                const core::AssColor ac = toAssColor(sampled);
                for (const int r : targets) {
                    if (const auto* cur = m_model->eventAt(r)) {
                        core::AssEvent updated = *cur;
                        auto rt = updated.richText();
                        if (m_eyedropperChannel == 3) rt.setOutlineColor(ac);
                        else if (m_eyedropperChannel == 4) rt.setShadowColor(ac);
                        else rt.setPrimaryColor(ac);
                        updated.text = rt.serialize();
                        if (updated.text != cur->text) {
                            changes.push_back(BatchEditEventsCommand::RowChange{r, *cur, std::move(updated)});
                        }
                    }
                }
                if (changes.size() == 1) {
                    auto& ch = changes.front();
                    m_undoStack->push(new EditEventCommand(
                        m_model, ch.row, std::move(ch.before), std::move(ch.after),
                        QStringLiteral("Eyedropper Color"), EditMergeGroup::Color
                    ));
                } else if (changes.size() > 1) {
                    const size_t count = changes.size();
                    m_undoStack->push(new BatchEditEventsCommand(
                        m_model, std::move(changes),
                        QStringLiteral("Eyedropper Color (%1 clips)").arg(count),
                        EditMergeGroup::Color
                    ));
                }
            }
            emit colorSampled(sampled, m_eyedropperChannel);
            emit statusMessage(QStringLiteral("Sampled %1").arg(sampled.name().toUpper()));
            update();
        }
        event->accept();
        return;
    }

    const auto* ev = (m_model && activeRow() >= 0) ? m_model->eventAt(activeRow()) : nullptr;
    if (!ev) {
        event->accept();
        return;
    }

    // Strict handle hit-miss rejection: clicking blank video space must NOT teleport handles!
    const DragHandle hit = hitTestHandle(pos, *ev);
    if (hit == DragHandle::None) {
        event->accept();
        return;
    }

    m_dragHandle = hit;
    m_dragThresholdCrossed = false;
    m_dragOriginal = *ev;
    m_dragModified = false;
    m_dragStartWidget = pos;
    m_dragStartScript = widgetToScript(pos);
    m_origAnchorScript = resolveAnchorScript(*ev);

    m_dragOriginals.clear();
    m_dragOrigAnchors.clear();
    const bool multiEligible = (hit == DragHandle::PosMain ||
                                hit == DragHandle::ScaleX || hit == DragHandle::ScaleY || hit == DragHandle::ScaleUniform ||
                                hit == DragHandle::RotateRing ||
                                hit == DragHandle::Rotate3DX || hit == DragHandle::Rotate3DY || hit == DragHandle::Rotate3DBoth);
    const auto curSelected = selectedRows();
    if (multiEligible && !curSelected.empty()) {
        for (const int r : curSelected) {
            if (const auto* sev = m_model->eventAt(r)) {
                m_dragOriginals.emplace(r, *sev);
                m_dragOrigAnchors.emplace(r, resolveAnchorScript(*sev));
            }
        }
    }
    if (m_dragOriginals.empty()) {
        const int curActive = activeRow();
        m_dragOriginals.emplace(curActive, *ev);
        m_dragOrigAnchors.emplace(curActive, m_origAnchorScript);
    }

    const auto rt = ev->richText();
    const auto* st = m_model->document().findStyle(ev->style);
    if (m_mode == VisualToolMode::Scale) {
        m_origScaleX = rt.scaleX().value_or(st ? st->scaleX : 100.0);
        m_origScaleY = rt.scaleY().value_or(st ? st->scaleY : 100.0);
    } else if (m_mode == VisualToolMode::RotateOrigin) {
        m_origRotZ = rt.rotationZ().value_or(st ? st->angle : 0.0);
        if (hit == DragHandle::RotateRing) {
            const QPointF pivotS = resolvePivotScript(*ev, m_origAnchorScript);
            const QPointF pivotW = scriptToWidget(pivotS.x(), pivotS.y());
            m_dragStartAngleDeg = std::atan2(pos.y() - pivotW.y(), pos.x() - pivotW.x()) * 180.0 / std::numbers::pi_v<double>;
        }
    } else if (m_mode == VisualToolMode::Rotate3D) {
        m_origRotX = rt.rotationX().value_or(0.0);
        m_origRotY = rt.rotationY().value_or(0.0);
    } else if (m_mode == VisualToolMode::RectClip) {
        const auto clip = rt.rectClip();
        m_origClip = clip.value_or(core::AssRectClip{
            static_cast<double>(m_playResX) * 0.15,
            static_cast<double>(m_playResY) * 0.15,
            static_cast<double>(m_playResX) * 0.85,
            static_cast<double>(m_playResY) * 0.85,
            false
        });
    } else if (m_mode == VisualToolMode::VectorClip) {
        m_dragOrigVectorNodes = m_vectorNodes;
        m_dragVectorNodeIndex = -1;
        const QPointF sp = m_dragStartScript;
        switch (m_vectorClipSubTool) {
            case VectorClipSubTool::Drag: {
                m_dragVectorNodeIndex = hitTestVectorNode(pos);
                break;
            }
            case VectorClipSubTool::Line: {
                m_vectorNodes.push_back(VectorClipNode{m_vectorNodes.empty() ? 'm' : 'l', sp.x(), sp.y()});
                m_dragVectorNodeIndex = static_cast<int>(m_vectorNodes.size()) - 1;
                core::AssEvent up = *ev;
                writeVectorClipToEvent(up);
                std::map<int, core::AssEvent> batch;
                batch.emplace(activeRow(), std::move(up));
                applyLiveBatchMutation(batch);
                break;
            }
            case VectorClipSubTool::Bicubic: {
                if (m_vectorNodes.empty()) {
                    m_vectorNodes.push_back(VectorClipNode{'m', sp.x(), sp.y()});
                } else {
                    const auto& prev = m_vectorNodes.back();
                    const double dx = sp.x() - prev.x;
                    const double dy = sp.y() - prev.y;
                    m_vectorNodes.push_back(VectorClipNode{'b', prev.x + dx * 0.33, prev.y + dy * 0.33});
                    m_vectorNodes.push_back(VectorClipNode{'b', prev.x + dx * 0.66, prev.y + dy * 0.66});
                    m_vectorNodes.push_back(VectorClipNode{'b', sp.x(), sp.y()});
                }
                m_dragVectorNodeIndex = static_cast<int>(m_vectorNodes.size()) - 1;
                core::AssEvent up = *ev;
                writeVectorClipToEvent(up);
                std::map<int, core::AssEvent> batch;
                batch.emplace(activeRow(), std::move(up));
                applyLiveBatchMutation(batch);
                break;
            }
            case VectorClipSubTool::Convert: {
                const int idx = hitTestVectorNode(pos);
                if (idx > 0 && static_cast<size_t>(idx) < m_vectorNodes.size()) {
                    auto& node = m_vectorNodes[static_cast<size_t>(idx)];
                    if (node.cmd == 'l') {
                        const auto& prev = m_vectorNodes[static_cast<size_t>(idx - 1)];
                        const double dx = node.x - prev.x;
                        const double dy = node.y - prev.y;
                        node.cmd = 'b';
                        m_vectorNodes.insert(
                            m_vectorNodes.begin() + idx,
                            {
                                VectorClipNode{'b', prev.x + dx * 0.33, prev.y + dy * 0.33},
                                VectorClipNode{'b', prev.x + dx * 0.66, prev.y + dy * 0.66}
                            }
                        );
                    } else if (node.cmd == 'b') {
                        node.cmd = 'l';
                    }
                    core::AssEvent up = *ev;
                    writeVectorClipToEvent(up);
                    std::map<int, core::AssEvent> batch;
                    batch.emplace(activeRow(), std::move(up));
                    applyLiveBatchMutation(batch);
                }
                break;
            }
            case VectorClipSubTool::Split: {
                const int segIdx = hitTestVectorSegment(pos, 18.0);
                if (segIdx >= 0 && static_cast<size_t>(segIdx) < m_vectorNodes.size()) {
                    const size_t nextIdx = (static_cast<size_t>(segIdx) + 1) % m_vectorNodes.size();
                    const double mx = (m_vectorNodes[static_cast<size_t>(segIdx)].x + m_vectorNodes[nextIdx].x) * 0.5;
                    const double my = (m_vectorNodes[static_cast<size_t>(segIdx)].y + m_vectorNodes[nextIdx].y) * 0.5;
                    m_vectorNodes.insert(m_vectorNodes.begin() + segIdx + 1, VectorClipNode{'l', mx, my});
                    m_dragVectorNodeIndex = segIdx + 1;
                    core::AssEvent up = *ev;
                    writeVectorClipToEvent(up);
                    std::map<int, core::AssEvent> batch;
                    batch.emplace(activeRow(), std::move(up));
                    applyLiveBatchMutation(batch);
                }
                break;
            }
            case VectorClipSubTool::Remove: {
                const int idx = hitTestVectorNode(pos);
                if (idx >= 0 && static_cast<size_t>(idx) < m_vectorNodes.size()) {
                    m_vectorNodes.erase(m_vectorNodes.begin() + idx);
                    if (!m_vectorNodes.empty()) {
                        m_vectorNodes[0].cmd = 'm';
                    }
                    core::AssEvent up = *ev;
                    writeVectorClipToEvent(up);
                    std::map<int, core::AssEvent> batch;
                    batch.emplace(activeRow(), std::move(up));
                    applyLiveBatchMutation(batch);
                }
                break;
            }
            case VectorClipSubTool::Freehand: {
                m_vectorNodes.push_back(VectorClipNode{m_vectorNodes.empty() ? 'm' : 'l', sp.x(), sp.y()});
                m_dragHandle = DragHandle::VectorFreehand;
                core::AssEvent up = *ev;
                writeVectorClipToEvent(up);
                std::map<int, core::AssEvent> batch;
                batch.emplace(activeRow(), std::move(up));
                applyLiveBatchMutation(batch);
                break;
            }
            case VectorClipSubTool::Smooth: {
                const int idx = hitTestVectorNode(pos);
                if (idx >= 0 && m_vectorNodes.size() >= 3) {
                    const size_t n = m_vectorNodes.size();
                    const size_t cur = static_cast<size_t>(idx);
                    const size_t prev = (cur + n - 1) % n;
                    const size_t next = (cur + 1) % n;
                    m_vectorNodes[cur].x = (m_vectorNodes[prev].x + m_vectorNodes[cur].x + m_vectorNodes[next].x) / 3.0;
                    m_vectorNodes[cur].y = (m_vectorNodes[prev].y + m_vectorNodes[cur].y + m_vectorNodes[next].y) / 3.0;
                    core::AssEvent up = *ev;
                    writeVectorClipToEvent(up);
                    std::map<int, core::AssEvent> batch;
                    batch.emplace(activeRow(), std::move(up));
                    applyLiveBatchMutation(batch);
                }
                break;
            }
        }
    }

    setFocus(Qt::MouseFocusReason);
    if (hit == DragHandle::PosMain || hit == DragHandle::MoveStart || hit == DragHandle::MoveEnd ||
        hit == DragHandle::OriginPivot || (hit == DragHandle::VectorNode && m_dragVectorNodeIndex >= 0)) {
        setCursor(Qt::ClosedHandCursor);
    }
    event->accept();
}

void VideoOverlayWidget::mouseMoveEvent(QMouseEvent* event) {
    if (m_handPanOverride) {
        setCursor(Qt::OpenHandCursor);
        QWidget::mouseMoveEvent(event);
        return;
    }
    const QPointF pos = event->position();
    m_hoverPos = pos;
    m_hoverInside = true;

    if (m_mode == VisualToolMode::Eyedropper) {
        m_lastSampledColor = samplePixelAt(pos.toPoint());
        setCursor(Qt::CrossCursor);
        update();
        event->accept();
        return;
    }

    if (m_dragHandle == DragHandle::None) {
        const auto* ev = (m_model && activeRow() >= 0) ? m_model->eventAt(activeRow()) : nullptr;
        const DragHandle hovered = ev ? hitTestHandle(pos, *ev) : DragHandle::None;
        if (hovered != m_hoverHandle) {
            m_hoverHandle = hovered;
            setCursor(cursorForHandle(hovered));
        }
        update();
        return;
    }

    // 3px drag hysteresis (prevents accidental 1x1 \clip or micro-nudge on click)
    if (!m_dragThresholdCrossed) {
        const double dSq = distSq(pos, m_dragStartWidget);
        if (dSq < 9.0) {
            return;
        }
        m_dragThresholdCrossed = true;
    }

    const QPointF curScript = widgetToScript(pos);
    const QPointF deltaScript = curScript - m_dragStartScript;
    const bool shiftHeld = (event->modifiers() & Qt::ShiftModifier) != 0;
    const bool ctrlHeld = (event->modifiers() & Qt::ControlModifier) != 0;

    std::map<int, core::AssEvent> updatedBatch;

    switch (m_dragHandle) {
        case DragHandle::PosMain: {
            double dx = deltaScript.x();
            double dy = deltaScript.y();
            if (shiftHeld) {
                if (std::abs(dx) >= std::abs(dy)) dy = 0.0;
                else dx = 0.0;
            }
            for (const auto& [row, origEv] : m_dragOriginals) {
                core::AssEvent up = origEv;
                auto rt = up.richText();
                const QPointF origA = m_dragOrigAnchors.at(row);
                rt.setPos(origA.x() + dx, origA.y() + dy);
                up.text = rt.serialize();
                updatedBatch.emplace(row, std::move(up));
            }
            break;
        }
        case DragHandle::MoveStart:
        case DragHandle::MoveEnd: {
            core::AssEvent up = m_dragOriginal;
            auto rt = up.richText();
            auto mv = rt.move().value_or(core::AssMove{m_origAnchorScript.x(), m_origAnchorScript.y(), m_origAnchorScript.x(), m_origAnchorScript.y(), std::nullopt, std::nullopt});
            double dx = deltaScript.x();
            double dy = deltaScript.y();
            if (shiftHeld) {
                if (std::abs(dx) >= std::abs(dy)) dy = 0.0;
                else dx = 0.0;
            }
            if (m_dragHandle == DragHandle::MoveStart) {
                mv.x1 += dx;
                mv.y1 += dy;
            } else {
                mv.x2 += dx;
                mv.y2 += dy;
            }
            rt.setMove(mv);
            up.text = rt.serialize();
            updatedBatch.emplace(activeRow(), std::move(up));
            break;
        }
        case DragHandle::ScaleX:
        case DragHandle::ScaleY:
        case DragHandle::ScaleUniform: {
            const double dxPx = pos.x() - m_dragStartWidget.x();
            const double dyPx = m_dragStartWidget.y() - pos.y();
            double nextX = m_origScaleX;
            double nextY = m_origScaleY;
            if (m_dragHandle == DragHandle::ScaleX) {
                nextX = std::clamp(m_origScaleX + (dxPx / kScaleArmPx) * 100.0, 5.0, 800.0);
                if (shiftHeld) nextY = nextX;
            } else if (m_dragHandle == DragHandle::ScaleY) {
                nextY = std::clamp(m_origScaleY + (dyPx / kScaleArmPx) * 100.0, 5.0, 800.0);
                if (shiftHeld) nextX = nextY;
            } else {
                const double avgDelta = ((dxPx + dyPx) * 0.5 / kScaleArmPx) * 100.0;
                nextX = std::clamp(m_origScaleX + avgDelta, 5.0, 800.0);
                nextY = std::clamp(m_origScaleY + avgDelta, 5.0, 800.0);
            }
            if (ctrlHeld) {
                nextX = std::round(nextX / 5.0) * 5.0;
                nextY = std::round(nextY / 5.0) * 5.0;
            }
            for (const auto& [row, origEv] : m_dragOriginals) {
                core::AssEvent up = origEv;
                auto rt = up.richText();
                if (m_dragHandle == DragHandle::ScaleX && !shiftHeld) {
                    rt.setScaleX(nextX);
                } else if (m_dragHandle == DragHandle::ScaleY && !shiftHeld) {
                    rt.setScaleY(nextY);
                } else {
                    rt.setScaleX(nextX);
                    rt.setScaleY(nextY);
                }
                up.text = rt.serialize();
                updatedBatch.emplace(row, std::move(up));
            }
            break;
        }
        case DragHandle::OriginPivot: {
            core::AssEvent up = m_dragOriginal;
            auto rt = up.richText();
            rt.setOrigin(curScript.x(), curScript.y());
            up.text = rt.serialize();
            updatedBatch.emplace(activeRow(), std::move(up));
            break;
        }
        case DragHandle::RotateRing: {
            const QPointF pivotS = resolvePivotScript(m_dragOriginal, m_origAnchorScript);
            const QPointF pivotW = scriptToWidget(pivotS.x(), pivotS.y());
            const double curAngleDeg = std::atan2(pos.y() - pivotW.y(), pos.x() - pivotW.x()) * 180.0 / std::numbers::pi_v<double>;
            double nextRot = m_origRotZ - (curAngleDeg - m_dragStartAngleDeg);
            while (nextRot > 180.0) nextRot -= 360.0;
            while (nextRot < -180.0) nextRot += 360.0;
            if (ctrlHeld || shiftHeld) {
                nextRot = std::round(nextRot / 15.0) * 15.0;
            }
            for (const auto& [row, origEv] : m_dragOriginals) {
                core::AssEvent up = origEv;
                auto rt = up.richText();
                rt.setRotationZ(nextRot);
                up.text = rt.serialize();
                updatedBatch.emplace(row, std::move(up));
            }
            break;
        }
        case DragHandle::Rotate3DX:
        case DragHandle::Rotate3DY:
        case DragHandle::Rotate3DBoth: {
            const double dxPx = pos.x() - m_dragStartWidget.x();
            const double dyPx = m_dragStartWidget.y() - pos.y();
            double nextRx = m_origRotX;
            double nextRy = m_origRotY;
            if (m_dragHandle == DragHandle::Rotate3DX || m_dragHandle == DragHandle::Rotate3DBoth) {
                nextRx = m_origRotX + dyPx * 0.6;
                while (nextRx > 180.0) nextRx -= 360.0;
                while (nextRx < -180.0) nextRx += 360.0;
                if (ctrlHeld || shiftHeld) nextRx = std::round(nextRx / 15.0) * 15.0;
            }
            if (m_dragHandle == DragHandle::Rotate3DY || m_dragHandle == DragHandle::Rotate3DBoth) {
                nextRy = m_origRotY + dxPx * 0.6;
                while (nextRy > 180.0) nextRy -= 360.0;
                while (nextRy < -180.0) nextRy += 360.0;
                if (ctrlHeld || shiftHeld) nextRy = std::round(nextRy / 15.0) * 15.0;
            }
            for (const auto& [row, origEv] : m_dragOriginals) {
                core::AssEvent up = origEv;
                auto rt = up.richText();
                if (m_dragHandle == DragHandle::Rotate3DX || m_dragHandle == DragHandle::Rotate3DBoth) {
                    rt.setRotationX(nextRx);
                }
                if (m_dragHandle == DragHandle::Rotate3DY || m_dragHandle == DragHandle::Rotate3DBoth) {
                    rt.setRotationY(nextRy);
                }
                up.text = rt.serialize();
                updatedBatch.emplace(row, std::move(up));
            }
            break;
        }
        case DragHandle::ClipTL:
        case DragHandle::ClipTR:
        case DragHandle::ClipBL:
        case DragHandle::ClipBR:
        case DragHandle::ClipNewRect: {
            core::AssEvent up = m_dragOriginal;
            auto rt = up.richText();
            if (m_dragHandle == DragHandle::ClipTL)
                rt.setRectClip(curScript.x(), curScript.y(), m_origClip.x2, m_origClip.y2, m_origClip.inverse);
            else if (m_dragHandle == DragHandle::ClipTR)
                rt.setRectClip(m_origClip.x1, curScript.y(), curScript.x(), m_origClip.y2, m_origClip.inverse);
            else if (m_dragHandle == DragHandle::ClipBL)
                rt.setRectClip(curScript.x(), m_origClip.y1, m_origClip.x2, curScript.y(), m_origClip.inverse);
            else if (m_dragHandle == DragHandle::ClipBR)
                rt.setRectClip(m_origClip.x1, m_origClip.y1, curScript.x(), curScript.y(), m_origClip.inverse);
            else
                rt.setRectClip(m_dragStartScript.x(), m_dragStartScript.y(), curScript.x(), curScript.y(), m_origClip.inverse);
            up.text = rt.serialize();
            updatedBatch.emplace(activeRow(), std::move(up));
            break;
        }
        case DragHandle::VectorNode: {
            if (m_dragVectorNodeIndex >= 0 && static_cast<size_t>(m_dragVectorNodeIndex) < m_vectorNodes.size()) {
                m_vectorNodes[static_cast<size_t>(m_dragVectorNodeIndex)].x = curScript.x();
                m_vectorNodes[static_cast<size_t>(m_dragVectorNodeIndex)].y = curScript.y();
                core::AssEvent up = m_dragOriginal;
                writeVectorClipToEvent(up);
                updatedBatch.emplace(activeRow(), std::move(up));
            }
            break;
        }
        case DragHandle::VectorFreehand: {
            if (!m_vectorNodes.empty()) {
                const auto& last = m_vectorNodes.back();
                const QPointF lastW = scriptToWidget(last.x, last.y);
                if (distSq(pos, lastW) >= 36.0) {
                    m_vectorNodes.push_back(VectorClipNode{'l', curScript.x(), curScript.y()});
                    core::AssEvent up = m_dragOriginal;
                    writeVectorClipToEvent(up);
                    updatedBatch.emplace(activeRow(), std::move(up));
                }
            }
            break;
        }
        case DragHandle::None:
        default:
            return;
    }

    applyLiveBatchMutation(updatedBatch);
    event->accept();
}

void VideoOverlayWidget::mouseReleaseEvent(QMouseEvent* event) {
    if (m_dragHandle != DragHandle::None && event->button() == Qt::LeftButton) {
        QString desc = QStringLiteral("Visual Typesetting Edit");
        switch (m_dragHandle) {
            case DragHandle::PosMain:
            case DragHandle::MoveStart:
            case DragHandle::MoveEnd:       desc = QStringLiteral("Move Subtitle on Video"); break;
            case DragHandle::ScaleX:
            case DragHandle::ScaleY:
            case DragHandle::ScaleUniform:  desc = QStringLiteral("Scale Subtitle on Video"); break;
            case DragHandle::RotateRing:    desc = QStringLiteral("Rotate Subtitle on Video"); break;
            case DragHandle::Rotate3DX:
            case DragHandle::Rotate3DY:
            case DragHandle::Rotate3DBoth:  desc = QStringLiteral("3D Rotate Subtitle (\\frx/\\fry)"); break;
            case DragHandle::OriginPivot:   desc = QStringLiteral("Move Rotation Origin"); break;
            case DragHandle::ClipTL:
            case DragHandle::ClipTR:
            case DragHandle::ClipBL:
            case DragHandle::ClipBR:
            case DragHandle::ClipNewRect:   desc = QStringLiteral("Edit Rectangular Clip"); break;
            case DragHandle::VectorNode:
            case DragHandle::VectorFreehand: desc = QStringLiteral("Edit Vector Clip (\\clip(m ...))"); break;
            case DragHandle::None:
            default: break;
        }
        m_dragHandle = DragHandle::None;
        m_dragVectorNodeIndex = -1;
        m_dragThresholdCrossed = false;
        commitDragUndo(desc);
        const core::AssEvent* curEv = (m_model && activeRow() >= 0) ? m_model->eventAt(activeRow()) : nullptr;
        m_hoverHandle = curEv ? hitTestHandle(event->position(), *curEv) : DragHandle::None;
        setCursor(cursorForHandle(m_hoverHandle));
        event->accept();
        return;
    }
    QWidget::mouseReleaseEvent(event);
}

void VideoOverlayWidget::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && m_dragHandle != DragHandle::None) {
        revertActiveDrag();
        emit statusMessage(QStringLiteral("Cancelled visual edit"));
        event->accept();
        return;
    }
    QWidget::keyPressEvent(event);
}

void VideoOverlayWidget::focusOutEvent(QFocusEvent* event) {
    if (m_dragHandle != DragHandle::None) {
        revertActiveDrag();
    }
    QWidget::focusOutEvent(event);
}

void VideoOverlayWidget::leaveEvent(QEvent* event) {
    if (m_hoverInside) {
        m_hoverInside = false;
        update();
    }
    QWidget::leaveEvent(event);
}

} // namespace aegicut::ui
