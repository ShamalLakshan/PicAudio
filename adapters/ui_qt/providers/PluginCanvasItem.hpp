#pragma once

#include <QImage>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QString>
#include <QTimer>

class QtBridge;

/**
 * @brief Pull-based QQuickPaintedItem rendering CPU RGBA8888 frames from
 * PICAUDIO_PANEL_NODE_CANVAS plugin nodes.
 */
class PluginCanvasItem : public QQuickPaintedItem {
  Q_OBJECT

  Q_PROPERTY(QObject *bridge READ bridge WRITE setBridge NOTIFY bridgeChanged)
  Q_PROPERTY(QString pluginId READ pluginId WRITE setPluginId NOTIFY
                 pluginIdChanged)
  Q_PROPERTY(
      QString panelId READ panelId WRITE setPanelId NOTIFY panelIdChanged)
  Q_PROPERTY(QString controlId READ controlId WRITE setControlId NOTIFY
                 controlIdChanged)
  Q_PROPERTY(int intervalMs READ intervalMs WRITE setIntervalMs NOTIFY
                 intervalMsChanged)
  Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)

public:
  explicit PluginCanvasItem(QQuickItem *parent = nullptr);
  ~PluginCanvasItem() override = default;

  [[nodiscard]] QObject *bridge() const;
  void setBridge(QObject *bridge);

  [[nodiscard]] QString pluginId() const { return m_pluginId; }
  void setPluginId(const QString &pluginId);

  [[nodiscard]] QString panelId() const { return m_panelId; }
  void setPanelId(const QString &panelId);

  [[nodiscard]] QString controlId() const { return m_controlId; }
  void setControlId(const QString &controlId);

  [[nodiscard]] int intervalMs() const { return m_intervalMs; }
  void setIntervalMs(int ms);

  [[nodiscard]] bool active() const { return m_active; }
  void setActive(bool active);

  void paint(QPainter *painter) override;

signals:
  void bridgeChanged();
  void pluginIdChanged();
  void panelIdChanged();
  void controlIdChanged();
  void intervalMsChanged();
  void activeChanged();

protected:
  void itemChange(ItemChange change, const ItemChangeData &value) override;
  void geometryChange(const QRectF &newGeometry,
                      const QRectF &oldGeometry) override;

private:
  void syncTimerState();
  void pullNextFrame();

  QPointer<QtBridge> m_bridge;
  QString m_pluginId;
  QString m_panelId;
  QString m_controlId;
  int m_intervalMs{33};
  bool m_active{true};
  QImage m_frame;
  QTimer m_timer;
};
