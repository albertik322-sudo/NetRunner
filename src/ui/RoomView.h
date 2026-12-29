#pragma once
#include <QQuickRhiItem>
#include <QVariantMap>
#include <QVector3D>
#include <memory>

class RoomRenderer;
class RoomData;

class RoomView : public QQuickRhiItem {
    Q_OBJECT
    Q_PROPERTY(QVariantMap layout READ layout WRITE setLayout NOTIFY layoutChanged)
    Q_PROPERTY(QVariantMap presentation READ presentation WRITE setPresentation NOTIFY presentationChanged)
    Q_PROPERTY(QVector3D orbit READ orbit WRITE setOrbit NOTIFY cameraChanged)
    Q_PROPERTY(QPointF pan READ pan WRITE setPan NOTIFY cameraChanged)
    Q_PROPERTY(QVector3D probe READ probe WRITE setProbe NOTIFY probeChanged)
    Q_PROPERTY(float seconds READ seconds WRITE setSeconds NOTIFY secondsChanged)
    Q_PROPERTY(float pulseMetres READ pulseMetres WRITE setPulseMetres NOTIFY pulseMetresChanged)
    Q_PROPERTY(double pulseRange READ pulseRange NOTIFY pulseRangeChanged)
    Q_PROPERTY(int loaded READ loaded NOTIFY progressChanged)
    Q_PROPERTY(int failed READ failed NOTIFY progressChanged)
    Q_PROPERTY(bool graphicsError READ graphicsError NOTIFY graphicsErrorChanged)
    Q_PROPERTY(int deviceCount READ deviceCount NOTIFY layoutChanged)
    Q_PROPERTY(int wallCount READ wallCount NOTIFY layoutChanged)
    Q_PROPERTY(QRectF bounds READ bounds NOTIFY layoutChanged)
    Q_PROPERTY(QVariantList radios READ radios NOTIFY surveyChanged)
    Q_PROPERTY(QVariantList markers READ markers NOTIFY markersChanged)
    Q_PROPERTY(QVariantList track READ track NOTIFY markersChanged)
    Q_PROPERTY(QVariantMap reading READ reading NOTIFY surveyChanged)
    Q_PROPERTY(QPointF pin READ pin NOTIFY markersChanged)
    Q_PROPERTY(double pixelsPerMetre READ pixelsPerMetre NOTIFY markersChanged)
public:
    explicit RoomView(QQuickItem* parent=nullptr);
    ~RoomView()override;
    QVariantMap layout()const;
    void setLayout(const QVariantMap& value);
    QVariantMap presentation()const;
    void setPresentation(const QVariantMap& value);
    QVector3D orbit()const;
    void setOrbit(QVector3D value);
    QPointF pan()const;
    void setPan(QPointF value);
    QVector3D probe()const;
    void setProbe(QVector3D value);
    float seconds()const;
    void setSeconds(float value);
    float pulseMetres()const;
    void setPulseMetres(float value);
    double pulseRange()const;
    int loaded()const;
    int failed()const;
    bool graphicsError()const;
    int deviceCount()const;
    int wallCount()const;
    QRectF bounds()const;
    QVariantList radios()const;
    QVariantList markers()const;
    QVariantList track()const;
    QVariantMap reading()const;
    QPointF pin()const;
    double pixelsPerMetre()const;
    Q_INVOKABLE QPointF onFloor(QPointF at)const;
    Q_INVOKABLE QVariantMap hit(QPointF at)const;
    // Computed on demand for the channel inspector, never per GPU frame.
    Q_INVOKABLE QVariantMap spectrum()const;
signals:
    void layoutChanged();
    void presentationChanged();
    void cameraChanged();
    void probeChanged();
    void secondsChanged();
    void pulseMetresChanged();
    void pulseRangeChanged();
    void progressChanged();
    void graphicsErrorChanged();
    void surveyChanged();
    void markersChanged();
protected:
    QQuickRhiItemRenderer* createRenderer()override;
    void geometryChange(const QRectF& rect,const QRectF& old)override;
private:
    friend class RoomRenderer;
    std::unique_ptr<RoomData> data;
    void updateCamera();
    void survey();
    void launch();
    void setGraphicsError(bool error);
};
