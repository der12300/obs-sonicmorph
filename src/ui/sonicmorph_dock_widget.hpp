/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#pragma once

#include "core/settings_model.hpp"
#include "obs/sonicmorph_source.hpp"

#include <QFrame>
#include <QString>
#include <QWidget>

#include <array>
#include <functional>
#include <string>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QDragEnterEvent;
class QDragLeaveEvent;
class QDragMoveEvent;
class QDropEvent;
class QHideEvent;
class QLabel;
class QProgressBar;
class QPushButton;
class QShowEvent;
class QSlider;
class QTabWidget;
class QTimer;

namespace sonicmorph {

class LogoDropZone : public QFrame {
	Q_OBJECT

public:
	explicit LogoDropZone(QWidget *parent = nullptr);
	~LogoDropZone() override = default;

	void setLogoPath(const QString &path);
	static bool isSupportedImageFile(const QString &path);

Q_SIGNALS:
	void logoFileDropped(const QString &path);

protected:
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dragMoveEvent(QDragMoveEvent *event) override;
	void dragLeaveEvent(QDragLeaveEvent *event) override;
	void dropEvent(QDropEvent *event) override;

private:
	void updateVisualStyle(bool dragHover);
	static QString extractSupportedImagePath(const QDropEvent *event);
	static QString extractSupportedImagePath(const QDragEnterEvent *event);

	QLabel *previewLabel_ = nullptr;
	QLabel *textLabel_ = nullptr;
	QString currentPath_;
};

class SonicMorphDockWidget : public QWidget {
	Q_OBJECT

public:
	explicit SonicMorphDockWidget(QWidget *parent = nullptr);
	~SonicMorphDockWidget() override;

	void refreshAll();

public Q_SLOTS:
	void onExternalSourceChanged(const QString &sourceName);

protected:
	void showEvent(QShowEvent *event) override;
	void hideEvent(QHideEvent *event) override;
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dropEvent(QDropEvent *event) override;

private Q_SLOTS:
	void onTelemetryTick();
	void onTargetSourceChanged(int index);
	void onRefreshSourcesClicked();

	void onVisualModeClicked(int modeIndex);
	void onAutoMorphToggled(bool checked);
	void onMorphIntervalChanged(int value);
	void onMorphNowClicked();
	void onRandomizeClicked();
	void onBurstClicked(int burstTypeValue);

	void onPaletteChanged(int index);
	void onPickColorClicked(int slotIndex);
	void onAutoHueDriftToggled(bool checked);
	void onLogoFileSelected(const QString &path);
	void onBrowseLogoClicked();
	void onClearLogoClicked();
	void onLogoScaleChanged(int value);
	void onLogoOpacityChanged(int value);
	void onLogoGlowChanged(int value);
	void onLogoOffsetXChanged(double value);
	void onLogoOffsetYChanged(double value);
	void onLogoReactModeChanged(int index);
	void onLogoBlendModeChanged(int index);
	void onShapeModeChanged(int index);
	void onShapeTypeChanged(int index);
	void onShapeScaleChanged(int value);
	void onShapeGlowChanged(int value);

	void onAudioSourceChanged(int index);
	void onRefreshAudioSourcesClicked();
	void onMixTrackChanged(int index);
	void onFollowVolumeToggled(bool checked);
	void onSensitivityChanged(int value);
	void onBassBoostChanged(int value);
	void onSmoothingChanged(int value);
	void onMotionSpeedChanged(int value);
	void onFeedbackStrengthChanged(int value);
	void onBgOpacityChanged(int value);
	void onRenderScaleChanged(int index);
	void onHdr16fToggled(bool checked);
	void onRtxLowLoadToggled(bool checked);

	void onPresetSelectionChanged(int index);
	void onApplyPresetClicked();
	void onSavePresetClicked();
	void onDeletePresetClicked();
	void onCopyObsRawLookClicked();
	void onCopyObsRawBurstClicked();
	void onCopyCSharpLookClicked();

private:
	QWidget *buildLiveTab();
	QWidget *buildGraphicsTab();
	QWidget *buildAudioGpuTab();
	QWidget *buildPresetsBotTab();

	void refreshSourceList(const QString &preferredName = QString());
	void refreshAudioSourceList();
	void refreshPresetList(const QString &preferredPreset = QString());
	void syncUiFromSnapshot(const SonicSourceSnapshot &snap);
	void setControlsEnabled(bool enabled);
	void updateColorSwatchButton(QPushButton *btn, const ColorRgba &color);
	void showClipboardToast(const QString &message);

	std::string currentSourceName() const;
	void applyConfigChange(const std::function<void(SonicConfig &)> &mutator);

	static std::string buildObsRawLookJson(const SonicSourceSnapshot &snap, bool matchedPreset);
	static std::string buildObsRawBurstJson(const SonicSourceSnapshot &snap);
	static std::string buildCSharpLookSnippet(const SonicSourceSnapshot &snap, bool matchedPreset);
	static bool snapshotMatchesPreset(const SonicConfig &cfg, const NamedPreset &preset);

	bool updatingUi_ = false;
	SonicConfig cachedConfig_;
	bool hasActiveSource_ = false;

	// Header: target source selector
	QComboBox *sourceCombo_ = nullptr;
	QPushButton *refreshSourceBtn_ = nullptr;
	QLabel *noSourceHintLabel_ = nullptr;
	QTabWidget *tabs_ = nullptr;

	// Tab 1: Live
	QTimer *telemetryTimer_ = nullptr;
	QProgressBar *bassMeter_ = nullptr;
	QProgressBar *midMeter_ = nullptr;
	QProgressBar *highMeter_ = nullptr;
	QProgressBar *beatMeter_ = nullptr;
	QLabel *activeModeStatusLabel_ = nullptr;
	std::array<QPushButton *, 5> modeButtons_{};
	QCheckBox *autoMorphCheck_ = nullptr;
	QSlider *morphIntervalSlider_ = nullptr;
	QLabel *morphIntervalValueLabel_ = nullptr;
	QPushButton *morphNowBtn_ = nullptr;
	QPushButton *randomizeBtn_ = nullptr;
	QPushButton *burstShockwaveBtn_ = nullptr;
	QPushButton *burstFlashBtn_ = nullptr;
	QPushButton *burstWarpBtn_ = nullptr;
	QPushButton *burstLogoSpinBtn_ = nullptr;

	// Tab 2: Graphics
	QComboBox *paletteCombo_ = nullptr;
	QPushButton *primaryColorBtn_ = nullptr;
	QPushButton *secondaryColorBtn_ = nullptr;
	QPushButton *accentColorBtn_ = nullptr;
	QCheckBox *autoHueDriftCheck_ = nullptr;
	LogoDropZone *logoDropZone_ = nullptr;
	QPushButton *browseLogoBtn_ = nullptr;
	QPushButton *clearLogoBtn_ = nullptr;
	QSlider *logoScaleSlider_ = nullptr;
	QLabel *logoScaleValueLabel_ = nullptr;
	QSlider *logoOpacitySlider_ = nullptr;
	QLabel *logoOpacityValueLabel_ = nullptr;
	QSlider *logoGlowSlider_ = nullptr;
	QLabel *logoGlowValueLabel_ = nullptr;
	QDoubleSpinBox *logoOffsetXSpin_ = nullptr;
	QDoubleSpinBox *logoOffsetYSpin_ = nullptr;
	QComboBox *logoReactCombo_ = nullptr;
	QComboBox *logoBlendCombo_ = nullptr;
	QComboBox *shapeModeCombo_ = nullptr;
	QComboBox *shapeTypeCombo_ = nullptr;
	QSlider *shapeScaleSlider_ = nullptr;
	QLabel *shapeScaleValueLabel_ = nullptr;
	QSlider *shapeGlowSlider_ = nullptr;
	QLabel *shapeGlowValueLabel_ = nullptr;

	// Tab 3: Audio & GPU
	QComboBox *audioSourceCombo_ = nullptr;
	QPushButton *refreshAudioBtn_ = nullptr;
	QComboBox *mixTrackCombo_ = nullptr;
	QCheckBox *followVolumeCheck_ = nullptr;
	QSlider *sensitivitySlider_ = nullptr;
	QLabel *sensitivityValueLabel_ = nullptr;
	QSlider *bassBoostSlider_ = nullptr;
	QLabel *bassBoostValueLabel_ = nullptr;
	QSlider *smoothingSlider_ = nullptr;
	QLabel *smoothingValueLabel_ = nullptr;
	QSlider *motionSpeedSlider_ = nullptr;
	QLabel *motionSpeedValueLabel_ = nullptr;
	QSlider *feedbackSlider_ = nullptr;
	QLabel *feedbackValueLabel_ = nullptr;
	QSlider *bgOpacitySlider_ = nullptr;
	QLabel *bgOpacityValueLabel_ = nullptr;
	QComboBox *renderScaleCombo_ = nullptr;
	QCheckBox *hdr16fCheck_ = nullptr;
	QCheckBox *rtxLowLoadCheck_ = nullptr;

	// Tab 4: Presets & Bot
	QComboBox *presetCombo_ = nullptr;
	QPushButton *applyPresetBtn_ = nullptr;
	QPushButton *savePresetBtn_ = nullptr;
	QPushButton *deletePresetBtn_ = nullptr;
	QPushButton *copyObsRawLookBtn_ = nullptr;
	QPushButton *copyObsRawBurstBtn_ = nullptr;
	QPushButton *copyCSharpLookBtn_ = nullptr;
	QLabel *clipboardToastLabel_ = nullptr;
	QTimer *toastTimer_ = nullptr;
};

} // namespace sonicmorph
