#include "PluginCanvasItem.hpp"
#include "QtBridge.hpp"
#include "plugin/PluginManager.hpp"

#include <QPainter>
#include <algorithm>
#include <cmath>

PluginCanvasItem::PluginCanvasItem(QQuickItem *parent)
    : QQuickPaintedItem(parent) {
  setAntialiasing(false);
  setOpaquePainting(false);

  m_timer.setInterval(m_intervalMs);
  connect(&m_timer, &QTimer::timeout, this, &PluginCanvasItem::pullNextFrame);
}

QObject *PluginCanvasItem::bridge() const { return m_bridge.data(); }

void PluginCanvasItem::setBridge(QObject *bridge) {
  auto *qb = qobject_cast<QtBridge *>(bridge);
  if (m_bridge.data() == qb) {
    return;
  }
  m_bridge = qb;
  emit bridgeChanged();
  syncTimerState();
  pullNextFrame();
}

void PluginCanvasItem::setPluginId(const QString &pluginId) {
  if (m_pluginId == pluginId) {
    return;
  }
  m_pluginId = pluginId;
  emit pluginIdChanged();
  syncTimerState();
  pullNextFrame();
}

void PluginCanvasItem::setPanelId(const QString &panelId) {
  if (m_panelId == panelId) {
    return;
  }
  m_panelId = panelId;
  emit panelIdChanged();
  syncTimerState();
  pullNextFrame();
}

void PluginCanvasItem::setControlId(const QString &controlId) {
  if (m_controlId == controlId) {
    return;
  }
  m_controlId = controlId;
  emit controlIdChanged();
  pullNextFrame();
}

void PluginCanvasItem::setIntervalMs(int ms) {
  const int clamped = std::clamp(ms <= 0 ? 33 : ms, 16, 1000);
  if (m_intervalMs == clamped) {
    return;
  }
  m_intervalMs = clamped;
  m_timer.setInterval(m_intervalMs);
  emit intervalMsChanged();
}

void PluginCanvasItem::setActive(bool active) {
  if (m_active == active) {
    return;
  }
  m_active = active;
  emit activeChanged();
  syncTimerState();
  if (m_active) {
    pullNextFrame();
  }
}

void PluginCanvasItem::itemChange(ItemChange change,
                                  const ItemChangeData &value) {
  QQuickPaintedItem::itemChange(change, value);
  if (change == ItemVisibleHasChanged || change == ItemSceneChange) {
    syncTimerState();
    if (isVisible()) {
      pullNextFrame();
    }
  }
}

void PluginCanvasItem::geometryChange(const QRectF &newGeometry,
                                      const QRectF &oldGeometry) {
  QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
  if (newGeometry.size() != oldGeometry.size()) {
    pullNextFrame();
  }
}

void PluginCanvasItem::syncTimerState() {
  const bool shouldRun = m_active && isVisible() && m_bridge &&
                         !m_pluginId.isEmpty() && !m_panelId.isEmpty();
  if (shouldRun) {
    if (!m_timer.isActive()) {
      m_timer.start();
    }
  } else {
    if (m_timer.isActive()) {
      m_timer.stop();
    }
  }
}

void PluginCanvasItem::pullNextFrame() {
  if (!m_active || !isVisible() || !m_bridge || m_pluginId.isEmpty() ||
      m_panelId.isEmpty()) {
    return;
  }
  auto *pm = m_bridge->pluginManager();
  if (!pm) {
    return;
  }

  const int w = std::clamp(static_cast<int>(std::lround(width())), 1, 1024);
  const int h = std::clamp(static_cast<int>(std::lround(height())), 1, 1024);
  if (width() < 1.0 || height() < 1.0) {
    return;
  }

  QImage next =
      pm->renderPluginPanelFrame(m_pluginId, m_panelId, m_controlId, w, h);
  if (!next.isNull()) {
    m_frame = std::move(next);
    update();
  }
}

void PluginCanvasItem::paint(QPainter *painter) {
  if (!painter || m_frame.isNull()) {
    return;
  }
  painter->drawImage(QRectF(0.0, 0.0, width(), height()), m_frame);
}
