/*
SonicMorph — Sound-Reactive Visual Screen for OBS Studio 33+
Copyright (C) 2026 der12300
Licensed under GPL-2.0-or-later.
*/

#include "ui/sonicmorph_dock.hpp"
#include "ui/sonicmorph_dock_widget.hpp"

#include "plugin-support.h"
#include "ws/ws_vendor.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QColor>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QDragEnterEvent>
#include <QDragLeaveEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMetaObject>
#include <QMimeData>
#include <QPixmap>
#include <QPointer>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QShowEvent>
#include <QSlider>
#include <QTabWidget>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace sonicmorph {

namespace {

constexpr const char *kDockId = "obs_sonicmorph_dock";
constexpr int kTelemetryIntervalMs = 66; // ~15 Hz while visible
constexpr int kToastDurationMs = 2500;

std::mutex g_dockMutex;
QPointer<SonicMorphDockWidget> g_dock;

struct ScopedBoolGuard {
	bool &flag;
	explicit ScopedBoolGuard(bool &f) : flag(f) { flag = true; }
	~ScopedBoolGuard() { flag = false; }
	ScopedBoolGuard(const ScopedBoolGuard &) = delete;
	ScopedBoolGuard &operator=(const ScopedBoolGuard &) = delete;
};

QColor to_qcolor(const ColorRgba &c)
{
	const int r = static_cast<int>(std::lround(std::clamp(c.r, 0.0f, 1.0f) * 255.0f));
	const int g = static_cast<int>(std::lround(std::clamp(c.g, 0.0f, 1.0f) * 255.0f));
	const int b = static_cast<int>(std::lround(std::clamp(c.b, 0.0f, 1.0f) * 255.0f));
	return QColor(r, g, b);
}

ColorRgba from_qcolor(const QColor &c)
{
	ColorRgba out;
	out.r = static_cast<float>(c.red()) / 255.0f;
	out.g = static_cast<float>(c.green()) / 255.0f;
	out.b = static_cast<float>(c.blue()) / 255.0f;
	out.a = 1.0f;
	return out;
}

bool colors_close(const ColorRgba &a, const ColorRgba &b)
{
	constexpr float kEps = 0.015f;
	return std::fabs(a.r - b.r) <= kEps && std::fabs(a.g - b.g) <= kEps && std::fabs(a.b - b.b) <= kEps;
}

std::string format_float_c(float value, int precision = 2)
{
	std::ostringstream oss;
	oss.imbue(std::locale::classic());
	oss << std::fixed << std::setprecision(precision) << static_cast<double>(value);
	return oss.str();
}

std::string csharp_escape(const std::string &s)
{
	std::string out;
	out.reserve(s.size() + 16);
	for (char ch : s) {
		if (ch == '\\')
			out += "\\\\";
		else if (ch == '"')
			out += "\\\"";
		else if (ch == '\n')
			out += "\\n";
		else if (ch == '\r')
			out += "\\r";
		else
			out.push_back(ch);
	}
	return out;
}

QWidget *wrap_in_scroll_area(QWidget *content)
{
	auto *scroll = new QScrollArea();
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	scroll->setWidget(content);
	return scroll;
}

QWidget *make_slider_row(QSlider *&sliderOut, QLabel *&valueLabelOut, int minVal, int maxVal, int initialVal,
			 const QString &initialText)
{
	auto *row = new QWidget();
	auto *layout = new QHBoxLayout(row);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(6);

	sliderOut = new QSlider(Qt::Horizontal, row);
	sliderOut->setRange(minVal, maxVal);
	sliderOut->setValue(initialVal);

	valueLabelOut = new QLabel(initialText, row);
	valueLabelOut->setMinimumWidth(44);
	valueLabelOut->setAlignment(Qt::AlignRight | Qt::AlignVCenter);

	layout->addWidget(sliderOut, 1);
	layout->addWidget(valueLabelOut, 0);
	return row;
}

QString mode_display_name(VisualMode mode)
{
	switch (mode) {
	case VisualMode::AuroraPlasma:
		return QString::fromUtf8(obs_module_text("SonicMorph.Mode.AuroraPlasma"));
	case VisualMode::NeonTunnel:
		return QString::fromUtf8(obs_module_text("SonicMorph.Mode.NeonTunnel"));
	case VisualMode::KaleidoscopeMandala:
		return QString::fromUtf8(obs_module_text("SonicMorph.Mode.KaleidoscopeMandala"));
	case VisualMode::SpectrumHalo:
		return QString::fromUtf8(obs_module_text("SonicMorph.Mode.SpectrumHalo"));
	case VisualMode::LiquidFeedback:
		return QString::fromUtf8(obs_module_text("SonicMorph.Mode.LiquidFeedback"));
	case VisualMode::Count:
	default:
		return QString::fromUtf8(obs_module_text("SonicMorph.Mode.AuroraPlasma"));
	}
}

void set_slider_if_idle(QSlider *slider, int value)
{
	if (!slider || slider->isSliderDown())
		return;
	if (slider->value() != value)
		slider->setValue(value);
}

void set_combo_index_safe(QComboBox *combo, int index)
{
	if (!combo || index < 0 || index >= combo->count())
		return;
	if (combo->currentIndex() != index)
		combo->setCurrentIndex(index);
}

void set_check_safe(QCheckBox *check, bool checked)
{
	if (!check)
		return;
	if (check->isChecked() != checked)
		check->setChecked(checked);
}

} // namespace

// ============================================================================
// LogoDropZone
// ============================================================================

LogoDropZone::LogoDropZone(QWidget *parent) : QFrame(parent)
{
	setAcceptDrops(true);
	setFrameShape(QFrame::StyledPanel);
	setMinimumHeight(68);

	auto *layout = new QHBoxLayout(this);
	layout->setContentsMargins(8, 6, 8, 6);
	layout->setSpacing(8);

	previewLabel_ = new QLabel(this);
	previewLabel_->setFixedSize(48, 48);
	previewLabel_->setAlignment(Qt::AlignCenter);
	previewLabel_->setText(QStringLiteral("PNG"));

	textLabel_ = new QLabel(QString::fromUtf8(obs_module_text("SonicMorph.Dock.LogoDropPrompt")), this);
	textLabel_->setWordWrap(true);
	textLabel_->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);

	layout->addWidget(previewLabel_, 0);
	layout->addWidget(textLabel_, 1);

	updateVisualStyle(false);
}

bool LogoDropZone::isSupportedImageFile(const QString &path)
{
	if (path.isEmpty())
		return false;
	const QString ext = QFileInfo(path).suffix().toLower();
	return ext == QStringLiteral("png") || ext == QStringLiteral("webp") || ext == QStringLiteral("jpg") ||
	       ext == QStringLiteral("jpeg") || ext == QStringLiteral("bmp") || ext == QStringLiteral("tga");
}

void LogoDropZone::setLogoPath(const QString &path)
{
	if (currentPath_ == path)
		return;
	currentPath_ = path;

	if (path.isEmpty()) {
		previewLabel_->setPixmap(QPixmap());
		previewLabel_->setText(QStringLiteral("PNG"));
		textLabel_->setText(QString::fromUtf8(obs_module_text("SonicMorph.Dock.LogoDropPrompt")));
		setToolTip(QString());
		return;
	}

	const QFileInfo info(path);
	textLabel_->setText(info.fileName().isEmpty() ? path : info.fileName());
	setToolTip(path);

	QPixmap pix(path);
	if (!pix.isNull()) {
		previewLabel_->setText(QString());
		previewLabel_->setPixmap(pix.scaled(44, 44, Qt::KeepAspectRatio, Qt::SmoothTransformation));
	} else {
		previewLabel_->setPixmap(QPixmap());
		previewLabel_->setText(info.suffix().toUpper().isEmpty() ? QStringLiteral("IMG")
									 : info.suffix().toUpper());
	}
}

void LogoDropZone::updateVisualStyle(bool dragHover)
{
	if (dragHover) {
		setStyleSheet(QStringLiteral(
			"QFrame { border: 2px dashed #00F5FF; border-radius: 6px; "
			"background-color: rgba(0, 245, 255, 35); }"));
	} else {
		setStyleSheet(QStringLiteral(
			"QFrame { border: 1px dashed rgba(160, 175, 200, 140); border-radius: 6px; "
			"background-color: rgba(255, 255, 255, 10); }"));
	}
}

QString LogoDropZone::extractSupportedImagePath(const QDragEnterEvent *event)
{
	if (!event || !event->mimeData() || !event->mimeData()->hasUrls())
		return {};
	const QList<QUrl> urls = event->mimeData()->urls();
	for (const QUrl &url : urls) {
		if (!url.isLocalFile())
			continue;
		const QString localPath = url.toLocalFile();
		if (isSupportedImageFile(localPath))
			return localPath;
	}
	return {};
}

QString LogoDropZone::extractSupportedImagePath(const QDropEvent *event)
{
	if (!event || !event->mimeData() || !event->mimeData()->hasUrls())
		return {};
	const QList<QUrl> urls = event->mimeData()->urls();
	for (const QUrl &url : urls) {
		if (!url.isLocalFile())
			continue;
		const QString localPath = url.toLocalFile();
		if (isSupportedImageFile(localPath))
			return localPath;
	}
	return {};
}

void LogoDropZone::dragEnterEvent(QDragEnterEvent *event)
{
	if (!extractSupportedImagePath(event).isEmpty()) {
		event->acceptProposedAction();
		updateVisualStyle(true);
		return;
	}
	event->ignore();
}

void LogoDropZone::dragMoveEvent(QDragMoveEvent *event)
{
	if (event && event->mimeData() && event->mimeData()->hasUrls()) {
		event->acceptProposedAction();
		return;
	}
	if (event)
		event->ignore();
}

void LogoDropZone::dragLeaveEvent(QDragLeaveEvent *event)
{
	updateVisualStyle(false);
	QFrame::dragLeaveEvent(event);
}

void LogoDropZone::dropEvent(QDropEvent *event)
{
	updateVisualStyle(false);
	const QString path = extractSupportedImagePath(event);
	if (!path.isEmpty()) {
		event->acceptProposedAction();
		Q_EMIT logoFileDropped(path);
		return;
	}
	event->ignore();
}

// ============================================================================
// SonicMorphDockWidget
// ============================================================================

SonicMorphDockWidget::SonicMorphDockWidget(QWidget *parent) : QWidget(parent)
{
	setAcceptDrops(true);
	setMinimumWidth(260);

	auto *rootLayout = new QVBoxLayout(this);
	rootLayout->setContentsMargins(6, 6, 6, 6);
	rootLayout->setSpacing(6);

	// Target source selector header
	auto *sourceRow = new QHBoxLayout();
	sourceRow->setContentsMargins(0, 0, 0, 0);
	sourceRow->setSpacing(4);

	auto *sourceLabel = new QLabel(QString::fromUtf8(obs_module_text("SonicMorph.Dock.TargetSource")), this);
	sourceCombo_ = new QComboBox(this);
	sourceCombo_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

	refreshSourceBtn_ = new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Refresh")), this);
	refreshSourceBtn_->setMaximumWidth(78);

	sourceRow->addWidget(sourceLabel, 0);
	sourceRow->addWidget(sourceCombo_, 1);
	sourceRow->addWidget(refreshSourceBtn_, 0);
	rootLayout->addLayout(sourceRow);

	noSourceHintLabel_ = new QLabel(QString::fromUtf8(obs_module_text("SonicMorph.Dock.NoSourceHint")), this);
	noSourceHintLabel_->setWordWrap(true);
	noSourceHintLabel_->setStyleSheet(QStringLiteral("QLabel { color: #FFA726; font-size: 11px; }"));
	noSourceHintLabel_->setVisible(false);
	rootLayout->addWidget(noSourceHintLabel_);

	// 4 Tabs wrapped in scroll areas
	tabs_ = new QTabWidget(this);
	tabs_->setDocumentMode(true);
	tabs_->addTab(wrap_in_scroll_area(buildLiveTab()),
		      QString::fromUtf8(obs_module_text("SonicMorph.Dock.Tab.Live")));
	tabs_->addTab(wrap_in_scroll_area(buildGraphicsTab()),
		      QString::fromUtf8(obs_module_text("SonicMorph.Dock.Tab.Graphics")));
	tabs_->addTab(wrap_in_scroll_area(buildAudioGpuTab()),
		      QString::fromUtf8(obs_module_text("SonicMorph.Dock.Tab.AudioGpu")));
	tabs_->addTab(wrap_in_scroll_area(buildPresetsBotTab()),
		      QString::fromUtf8(obs_module_text("SonicMorph.Dock.Tab.PresetsBot")));
	rootLayout->addWidget(tabs_, 1);

	// 15 Hz telemetry timer — started strictly inside showEvent()
	telemetryTimer_ = new QTimer(this);
	telemetryTimer_->setInterval(kTelemetryIntervalMs);
	connect(telemetryTimer_, &QTimer::timeout, this, &SonicMorphDockWidget::onTelemetryTick);

	// Toast reset timer
	toastTimer_ = new QTimer(this);
	toastTimer_->setSingleShot(true);
	connect(toastTimer_, &QTimer::timeout, this, [this]() {
		if (clipboardToastLabel_)
			clipboardToastLabel_->clear();
	});

	connect(sourceCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onTargetSourceChanged);
	connect(refreshSourceBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onRefreshSourcesClicked);

	refreshAll();
}

SonicMorphDockWidget::~SonicMorphDockWidget()
{
	if (telemetryTimer_)
		telemetryTimer_->stop();
	if (toastTimer_)
		toastTimer_->stop();
}

QWidget *SonicMorphDockWidget::buildLiveTab()
{
	auto *page = new QWidget();
	auto *layout = new QVBoxLayout(page);
	layout->setContentsMargins(4, 6, 4, 6);
	layout->setSpacing(8);

	// Live Bass/Mid/High & Beat Mini-Meter
	auto *meterGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.LiveMeters")), page);
	auto *meterForm = new QFormLayout(meterGroup);
	meterForm->setContentsMargins(8, 8, 8, 8);
	meterForm->setSpacing(4);

	auto makeMeter = [&](const QString &accentHex) {
		auto *bar = new QProgressBar(meterGroup);
		bar->setRange(0, 100);
		bar->setValue(0);
		bar->setTextVisible(false);
		bar->setFixedHeight(10);
		bar->setStyleSheet(QStringLiteral(
					   "QProgressBar { border: 1px solid rgba(255,255,255,30); border-radius: 3px; "
					   "background: rgba(0,0,0,60); } "
					   "QProgressBar::chunk { background-color: %1; border-radius: 2px; }")
					   .arg(accentHex));
		return bar;
	};

	bassMeter_ = makeMeter(QStringLiteral("#00F5FF"));
	midMeter_ = makeMeter(QStringLiteral("#FF00AA"));
	highMeter_ = makeMeter(QStringLiteral("#FFE600"));
	beatMeter_ = makeMeter(QStringLiteral("#FF4D4D"));

	meterForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Meter.Bass")), bassMeter_);
	meterForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Meter.Mid")), midMeter_);
	meterForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Meter.High")), highMeter_);
	meterForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Meter.Beat")), beatMeter_);

	activeModeStatusLabel_ = new QLabel(mode_display_name(VisualMode::AuroraPlasma), meterGroup);
	activeModeStatusLabel_->setStyleSheet(QStringLiteral("QLabel { font-size: 11px; color: #B8C4D4; }"));
	meterForm->addRow(activeModeStatusLabel_);
	layout->addWidget(meterGroup);

	// 5 Visual World Quick-Toggle Buttons
	auto *worldsGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.Worlds")), page);
	auto *worldsGrid = new QGridLayout(worldsGroup);
	worldsGrid->setContentsMargins(8, 8, 8, 8);
	worldsGrid->setSpacing(4);

	const std::array<QString, 5> modeLabels = {
		QString::fromUtf8(obs_module_text("SonicMorph.Mode.AuroraPlasma")),
		QString::fromUtf8(obs_module_text("SonicMorph.Mode.NeonTunnel")),
		QString::fromUtf8(obs_module_text("SonicMorph.Mode.KaleidoscopeMandala")),
		QString::fromUtf8(obs_module_text("SonicMorph.Mode.SpectrumHalo")),
		QString::fromUtf8(obs_module_text("SonicMorph.Mode.LiquidFeedback")),
	};

	for (int i = 0; i < 5; ++i) {
		auto *btn = new QPushButton(modeLabels[static_cast<size_t>(i)], worldsGroup);
		btn->setCheckable(true);
		modeButtons_[static_cast<size_t>(i)] = btn;
		const int row = i / 2;
		const int col = i % 2;
		if (i == 4)
			worldsGrid->addWidget(btn, row, 0, 1, 2);
		else
			worldsGrid->addWidget(btn, row, col);

		connect(btn, &QPushButton::clicked, this, [this, i]() { onVisualModeClicked(i); });
	}
	layout->addWidget(worldsGroup);

	// Auto-Morph & Morph Now / Randomize
	auto *morphGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.Morphing")), page);
	auto *morphLayout = new QVBoxLayout(morphGroup);
	morphLayout->setContentsMargins(8, 8, 8, 8);
	morphLayout->setSpacing(6);

	autoMorphCheck_ = new QCheckBox(QString::fromUtf8(obs_module_text("SonicMorph.AutoMorph")), morphGroup);
	morphLayout->addWidget(autoMorphCheck_);

	auto *morphForm = new QFormLayout();
	morphForm->setContentsMargins(0, 0, 0, 0);
	morphForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.MorphInterval")),
			  make_slider_row(morphIntervalSlider_, morphIntervalValueLabel_, 5, 120, 24,
					  QStringLiteral("24 s")));
	morphLayout->addLayout(morphForm);

	auto *morphBtns = new QHBoxLayout();
	morphBtns->setSpacing(6);
	morphNowBtn_ = new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Btn.MorphNow")), morphGroup);
	randomizeBtn_ = new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Btn.Randomize")), morphGroup);
	morphBtns->addWidget(morphNowBtn_, 1);
	morphBtns->addWidget(randomizeBtn_, 1);
	morphLayout->addLayout(morphBtns);
	layout->addWidget(morphGroup);

	// 4 Quick Burst Buttons
	auto *burstGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.QuickBursts")), page);
	auto *burstGrid = new QGridLayout(burstGroup);
	burstGrid->setContentsMargins(8, 8, 8, 8);
	burstGrid->setSpacing(4);

	burstShockwaveBtn_ =
		new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Burst.Shockwave")), burstGroup);
	burstFlashBtn_ = new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Burst.Flash")), burstGroup);
	burstWarpBtn_ = new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Burst.Warp")), burstGroup);
	burstLogoSpinBtn_ =
		new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Burst.LogoSpin")), burstGroup);

	burstGrid->addWidget(burstShockwaveBtn_, 0, 0);
	burstGrid->addWidget(burstFlashBtn_, 0, 1);
	burstGrid->addWidget(burstWarpBtn_, 1, 0);
	burstGrid->addWidget(burstLogoSpinBtn_, 1, 1);
	layout->addWidget(burstGroup);

	layout->addStretch(1);

	connect(autoMorphCheck_, &QCheckBox::toggled, this, &SonicMorphDockWidget::onAutoMorphToggled);
	connect(morphIntervalSlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onMorphIntervalChanged);
	connect(morphNowBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onMorphNowClicked);
	connect(randomizeBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onRandomizeClicked);
	connect(burstShockwaveBtn_, &QPushButton::clicked, this,
		[this]() { onBurstClicked(static_cast<int>(BurstType::Shockwave)); });
	connect(burstFlashBtn_, &QPushButton::clicked, this,
		[this]() { onBurstClicked(static_cast<int>(BurstType::Flash)); });
	connect(burstWarpBtn_, &QPushButton::clicked, this,
		[this]() { onBurstClicked(static_cast<int>(BurstType::Warp)); });
	connect(burstLogoSpinBtn_, &QPushButton::clicked, this,
		[this]() { onBurstClicked(static_cast<int>(BurstType::LogoSpin)); });

	return page;
}

QWidget *SonicMorphDockWidget::buildGraphicsTab()
{
	auto *page = new QWidget();
	auto *layout = new QVBoxLayout(page);
	layout->setContentsMargins(4, 6, 4, 6);
	layout->setSpacing(8);

	// Palette & Color Swatches
	auto *colorGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.Colors")), page);
	auto *colorLayout = new QVBoxLayout(colorGroup);
	colorLayout->setContentsMargins(8, 8, 8, 8);
	colorLayout->setSpacing(6);

	auto *palForm = new QFormLayout();
	palForm->setContentsMargins(0, 0, 0, 0);
	paletteCombo_ = new QComboBox(colorGroup);
	paletteCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Palette.CyberNeon")),
			       static_cast<int>(PalettePreset::CyberNeon));
	paletteCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Palette.SunsetVapor")),
			       static_cast<int>(PalettePreset::SunsetVapor));
	paletteCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Palette.EmeraldPulse")),
			       static_cast<int>(PalettePreset::EmeraldPulse));
	paletteCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Palette.SolarFlare")),
			       static_cast<int>(PalettePreset::SolarFlare));
	paletteCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Palette.ArcticAurora")),
			       static_cast<int>(PalettePreset::ArcticAurora));
	paletteCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Palette.DeepViolet")),
			       static_cast<int>(PalettePreset::DeepViolet));
	paletteCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Palette.AutoRainbow")),
			       static_cast<int>(PalettePreset::AutoRainbow));
	paletteCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Palette.Custom")),
			       static_cast<int>(PalettePreset::Custom));
	palForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.PalettePreset")), paletteCombo_);
	colorLayout->addLayout(palForm);

	auto *swatchRow = new QHBoxLayout();
	swatchRow->setSpacing(4);
	primaryColorBtn_ = new QPushButton(colorGroup);
	secondaryColorBtn_ = new QPushButton(colorGroup);
	accentColorBtn_ = new QPushButton(colorGroup);
	primaryColorBtn_->setToolTip(QString::fromUtf8(obs_module_text("SonicMorph.PrimaryColor")));
	secondaryColorBtn_->setToolTip(QString::fromUtf8(obs_module_text("SonicMorph.SecondaryColor")));
	accentColorBtn_->setToolTip(QString::fromUtf8(obs_module_text("SonicMorph.AccentColor")));
	swatchRow->addWidget(primaryColorBtn_, 1);
	swatchRow->addWidget(secondaryColorBtn_, 1);
	swatchRow->addWidget(accentColorBtn_, 1);
	colorLayout->addLayout(swatchRow);

	autoHueDriftCheck_ = new QCheckBox(QString::fromUtf8(obs_module_text("SonicMorph.AutoHueDrift")), colorGroup);
	colorLayout->addWidget(autoHueDriftCheck_);
	layout->addWidget(colorGroup);

	// Logo PNG Drop Zone & Controls
	auto *logoGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.LogoOverlay")), page);
	auto *logoLayout = new QVBoxLayout(logoGroup);
	logoLayout->setContentsMargins(8, 8, 8, 8);
	logoLayout->setSpacing(6);

	logoDropZone_ = new LogoDropZone(logoGroup);
	logoLayout->addWidget(logoDropZone_);

	auto *logoBtnRow = new QHBoxLayout();
	logoBtnRow->setSpacing(6);
	browseLogoBtn_ = new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.BrowseLogo")), logoGroup);
	clearLogoBtn_ = new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.ClearLogo")), logoGroup);
	logoBtnRow->addWidget(browseLogoBtn_, 1);
	logoBtnRow->addWidget(clearLogoBtn_, 1);
	logoLayout->addLayout(logoBtnRow);

	auto *logoForm = new QFormLayout();
	logoForm->setContentsMargins(0, 0, 0, 0);
	logoForm->setSpacing(4);
	logoForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.LogoScale")),
			 make_slider_row(logoScaleSlider_, logoScaleValueLabel_, 5, 150, 38, QStringLiteral("38%")));
	logoForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.LogoOpacity")),
			 make_slider_row(logoOpacitySlider_, logoOpacityValueLabel_, 0, 100, 100,
					 QStringLiteral("100%")));
	logoForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.LogoGlow")),
			 make_slider_row(logoGlowSlider_, logoGlowValueLabel_, 0, 200, 75, QStringLiteral("75%")));

	auto *offsetRow = new QWidget(logoGroup);
	auto *offsetLayout = new QHBoxLayout(offsetRow);
	offsetLayout->setContentsMargins(0, 0, 0, 0);
	offsetLayout->setSpacing(4);
	logoOffsetXSpin_ = new QDoubleSpinBox(offsetRow);
	logoOffsetXSpin_->setRange(-0.5, 0.5);
	logoOffsetXSpin_->setSingleStep(0.02);
	logoOffsetXSpin_->setDecimals(2);
	logoOffsetXSpin_->setPrefix(QStringLiteral("X: "));
	logoOffsetYSpin_ = new QDoubleSpinBox(offsetRow);
	logoOffsetYSpin_->setRange(-0.5, 0.5);
	logoOffsetYSpin_->setSingleStep(0.02);
	logoOffsetYSpin_->setDecimals(2);
	logoOffsetYSpin_->setPrefix(QStringLiteral("Y: "));
	offsetLayout->addWidget(logoOffsetXSpin_, 1);
	offsetLayout->addWidget(logoOffsetYSpin_, 1);
	logoForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.Dock.LogoOffset")), offsetRow);

	logoReactCombo_ = new QComboBox(logoGroup);
	logoReactCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.LogoReact.PulseAndGlow")),
				 static_cast<int>(LogoReactMode::PulseAndGlow));
	logoReactCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.LogoReact.PulseOnly")),
				 static_cast<int>(LogoReactMode::PulseOnly));
	logoReactCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.LogoReact.FloatOrbit")),
				 static_cast<int>(LogoReactMode::FloatOrbit));
	logoReactCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.LogoReact.BeatBounce")),
				 static_cast<int>(LogoReactMode::BeatBounce));
	logoReactCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.LogoReact.BeatSpin")),
				 static_cast<int>(LogoReactMode::BeatSpin));
	logoReactCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.LogoReact.Static")),
				 static_cast<int>(LogoReactMode::Static));
	logoForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.LogoReactMode")), logoReactCombo_);

	logoBlendCombo_ = new QComboBox(logoGroup);
	logoBlendCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.LogoBlend.Normal")),
				 static_cast<int>(LogoBlendMode::Normal));
	logoBlendCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.LogoBlend.Additive")),
				 static_cast<int>(LogoBlendMode::Additive));
	logoBlendCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.LogoBlend.Screen")),
				 static_cast<int>(LogoBlendMode::Screen));
	logoForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.LogoBlendMode")), logoBlendCombo_);

	logoLayout->addLayout(logoForm);
	layout->addWidget(logoGroup);

	// Procedural Shapes
	auto *shapeGroup =
		new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.ProceduralShapes")), page);
	auto *shapeForm = new QFormLayout(shapeGroup);
	shapeForm->setContentsMargins(8, 8, 8, 8);
	shapeForm->setSpacing(4);

	shapeModeCombo_ = new QComboBox(shapeGroup);
	shapeModeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.ShapeMode.AutoFallback")),
				 static_cast<int>(ShapeMode::AutoFallback));
	shapeModeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.ShapeMode.AlwaysBehindLogo")),
				 static_cast<int>(ShapeMode::AlwaysBehindLogo));
	shapeModeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.ShapeMode.ShapesOnly")),
				 static_cast<int>(ShapeMode::ShapesOnly));
	shapeModeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.ShapeMode.Off")),
				 static_cast<int>(ShapeMode::Off));
	shapeForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.ShapeMode")), shapeModeCombo_);

	shapeTypeCombo_ = new QComboBox(shapeGroup);
	shapeTypeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Shape.WaveformRing")),
				 static_cast<int>(ShapeType::WaveformRing));
	shapeTypeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Shape.Ring")),
				 static_cast<int>(ShapeType::Ring));
	shapeTypeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Shape.Hexagon")),
				 static_cast<int>(ShapeType::Hexagon));
	shapeTypeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Shape.Diamond")),
				 static_cast<int>(ShapeType::Diamond));
	shapeTypeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Shape.Starburst")),
				 static_cast<int>(ShapeType::Starburst));
	shapeTypeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Shape.TrianglePrism")),
				 static_cast<int>(ShapeType::TrianglePrism));
	shapeTypeCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.Shape.DoubleOrbit")),
				 static_cast<int>(ShapeType::DoubleOrbit));
	shapeForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.ShapeType")), shapeTypeCombo_);

	shapeForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.ShapeScale")),
			  make_slider_row(shapeScaleSlider_, shapeScaleValueLabel_, 5, 150, 42, QStringLiteral("42%")));
	shapeForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.ShapeGlow")),
			  make_slider_row(shapeGlowSlider_, shapeGlowValueLabel_, 0, 200, 85, QStringLiteral("85%")));
	layout->addWidget(shapeGroup);

	layout->addStretch(1);

	connect(paletteCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onPaletteChanged);
	connect(primaryColorBtn_, &QPushButton::clicked, this, [this]() { onPickColorClicked(0); });
	connect(secondaryColorBtn_, &QPushButton::clicked, this, [this]() { onPickColorClicked(1); });
	connect(accentColorBtn_, &QPushButton::clicked, this, [this]() { onPickColorClicked(2); });
	connect(autoHueDriftCheck_, &QCheckBox::toggled, this, &SonicMorphDockWidget::onAutoHueDriftToggled);

	connect(logoDropZone_, &LogoDropZone::logoFileDropped, this, &SonicMorphDockWidget::onLogoFileSelected);
	connect(browseLogoBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onBrowseLogoClicked);
	connect(clearLogoBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onClearLogoClicked);
	connect(logoScaleSlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onLogoScaleChanged);
	connect(logoOpacitySlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onLogoOpacityChanged);
	connect(logoGlowSlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onLogoGlowChanged);
	connect(logoOffsetXSpin_, &QDoubleSpinBox::valueChanged, this, &SonicMorphDockWidget::onLogoOffsetXChanged);
	connect(logoOffsetYSpin_, &QDoubleSpinBox::valueChanged, this, &SonicMorphDockWidget::onLogoOffsetYChanged);
	connect(logoReactCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onLogoReactModeChanged);
	connect(logoBlendCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onLogoBlendModeChanged);

	connect(shapeModeCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onShapeModeChanged);
	connect(shapeTypeCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onShapeTypeChanged);
	connect(shapeScaleSlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onShapeScaleChanged);
	connect(shapeGlowSlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onShapeGlowChanged);

	return page;
}

QWidget *SonicMorphDockWidget::buildAudioGpuTab()
{
	auto *page = new QWidget();
	auto *layout = new QVBoxLayout(page);
	layout->setContentsMargins(4, 6, 4, 6);
	layout->setSpacing(8);

	// Audio Input & DSP
	auto *audioGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.AudioInput")), page);
	auto *audioLayout = new QVBoxLayout(audioGroup);
	audioLayout->setContentsMargins(8, 8, 8, 8);
	audioLayout->setSpacing(6);

	auto *audioForm = new QFormLayout();
	audioForm->setContentsMargins(0, 0, 0, 0);
	audioForm->setSpacing(4);

	audioSourceCombo_ = new QComboBox(audioGroup);
	audioForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.AudioSource")), audioSourceCombo_);

	refreshAudioBtn_ =
		new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.RefreshSources")), audioGroup);
	audioForm->addRow(QString(), refreshAudioBtn_);

	mixTrackCombo_ = new QComboBox(audioGroup);
	const QString trackFmt = QString::fromUtf8(obs_module_text("SonicMorph.Dock.TrackFormat"));
	for (int t = 0; t < 6; ++t) {
		mixTrackCombo_->addItem(trackFmt.arg(t + 1), t);
	}
	audioForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.MixTrack")), mixTrackCombo_);

	followVolumeCheck_ = new QCheckBox(QString::fromUtf8(obs_module_text("SonicMorph.FollowVolume")), audioGroup);
	audioForm->addRow(followVolumeCheck_);

	audioForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.Sensitivity")),
			  make_slider_row(sensitivitySlider_, sensitivityValueLabel_, 10, 400, 125,
					  QStringLiteral("1.25x")));
	audioForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.BassBoost")),
			  make_slider_row(bassBoostSlider_, bassBoostValueLabel_, 0, 300, 135,
					  QStringLiteral("1.35x")));
	audioForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.Smoothing")),
			  make_slider_row(smoothingSlider_, smoothingValueLabel_, 0, 98, 65, QStringLiteral("65%")));
	audioLayout->addLayout(audioForm);
	layout->addWidget(audioGroup);

	// Motion & RTX GPU Performance
	auto *gpuGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.MotionGpu")), page);
	auto *gpuForm = new QFormLayout(gpuGroup);
	gpuForm->setContentsMargins(8, 8, 8, 8);
	gpuForm->setSpacing(4);

	gpuForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.MotionSpeed")),
			make_slider_row(motionSpeedSlider_, motionSpeedValueLabel_, 10, 300, 100,
					QStringLiteral("1.00x")));
	gpuForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.FeedbackStrength")),
			make_slider_row(feedbackSlider_, feedbackValueLabel_, 0, 92, 35, QStringLiteral("35%")));
	gpuForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.BgOpacity")),
			make_slider_row(bgOpacitySlider_, bgOpacityValueLabel_, 0, 100, 100, QStringLiteral("100%")));

	renderScaleCombo_ = new QComboBox(gpuGroup);
	renderScaleCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.RenderScale.50")), 0.50);
	renderScaleCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.RenderScale.75")), 0.75);
	renderScaleCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.RenderScale.100")), 1.00);
	gpuForm->addRow(QString::fromUtf8(obs_module_text("SonicMorph.RenderScale")), renderScaleCombo_);

	hdr16fCheck_ = new QCheckBox(QString::fromUtf8(obs_module_text("SonicMorph.Hdr16f")), gpuGroup);
	gpuForm->addRow(hdr16fCheck_);

	rtxLowLoadCheck_ = new QCheckBox(QString::fromUtf8(obs_module_text("SonicMorph.RtxLowLoad")), gpuGroup);
	gpuForm->addRow(rtxLowLoadCheck_);

	layout->addWidget(gpuGroup);
	layout->addStretch(1);

	connect(audioSourceCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onAudioSourceChanged);
	connect(refreshAudioBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onRefreshAudioSourcesClicked);
	connect(mixTrackCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onMixTrackChanged);
	connect(followVolumeCheck_, &QCheckBox::toggled, this, &SonicMorphDockWidget::onFollowVolumeToggled);
	connect(sensitivitySlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onSensitivityChanged);
	connect(bassBoostSlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onBassBoostChanged);
	connect(smoothingSlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onSmoothingChanged);
	connect(motionSpeedSlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onMotionSpeedChanged);
	connect(feedbackSlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onFeedbackStrengthChanged);
	connect(bgOpacitySlider_, &QSlider::valueChanged, this, &SonicMorphDockWidget::onBgOpacityChanged);
	connect(renderScaleCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onRenderScaleChanged);
	connect(hdr16fCheck_, &QCheckBox::toggled, this, &SonicMorphDockWidget::onHdr16fToggled);
	connect(rtxLowLoadCheck_, &QCheckBox::toggled, this, &SonicMorphDockWidget::onRtxLowLoadToggled);

	return page;
}

QWidget *SonicMorphDockWidget::buildPresetsBotTab()
{
	auto *page = new QWidget();
	auto *layout = new QVBoxLayout(page);
	layout->setContentsMargins(4, 6, 4, 6);
	layout->setSpacing(8);

	// Presets Manager
	auto *presetGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.Presets")), page);
	auto *presetLayout = new QVBoxLayout(presetGroup);
	presetLayout->setContentsMargins(8, 8, 8, 8);
	presetLayout->setSpacing(6);

	presetCombo_ = new QComboBox(presetGroup);
	presetLayout->addWidget(presetCombo_);

	auto *presetBtnRow1 = new QHBoxLayout();
	presetBtnRow1->setSpacing(6);
	applyPresetBtn_ = new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.ApplyPreset")), presetGroup);
	savePresetBtn_ = new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.SavePreset")), presetGroup);
	presetBtnRow1->addWidget(applyPresetBtn_, 1);
	presetBtnRow1->addWidget(savePresetBtn_, 1);
	presetLayout->addLayout(presetBtnRow1);

	deletePresetBtn_ =
		new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.DeletePreset")), presetGroup);
	presetLayout->addWidget(deletePresetBtn_);
	layout->addWidget(presetGroup);

	// 1-Click Streamer.bot Copy Buttons
	auto *botGroup = new QGroupBox(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Group.StreamerBot")), page);
	auto *botLayout = new QVBoxLayout(botGroup);
	botLayout->setContentsMargins(8, 8, 8, 8);
	botLayout->setSpacing(6);

	auto *botHint = new QLabel(QString::fromUtf8(obs_module_text("SonicMorph.Dock.StreamerBotHint")), botGroup);
	botHint->setWordWrap(true);
	botHint->setStyleSheet(QStringLiteral("QLabel { font-size: 11px; color: #B8C4D4; }"));
	botLayout->addWidget(botHint);

	copyObsRawLookBtn_ =
		new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.CopyObsRawLook")), botGroup);
	copyObsRawBurstBtn_ =
		new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.CopyObsRawBurst")), botGroup);
	copyCSharpLookBtn_ =
		new QPushButton(QString::fromUtf8(obs_module_text("SonicMorph.Dock.CopyCSharpLook")), botGroup);

	botLayout->addWidget(copyObsRawLookBtn_);
	botLayout->addWidget(copyObsRawBurstBtn_);
	botLayout->addWidget(copyCSharpLookBtn_);

	clipboardToastLabel_ = new QLabel(botGroup);
	clipboardToastLabel_->setAlignment(Qt::AlignCenter);
	clipboardToastLabel_->setStyleSheet(
		QStringLiteral("QLabel { color: #4CE0B3; font-weight: bold; font-size: 11px; }"));
	clipboardToastLabel_->setMinimumHeight(18);
	botLayout->addWidget(clipboardToastLabel_);

	layout->addWidget(botGroup);
	layout->addStretch(1);

	connect(presetCombo_, &QComboBox::currentIndexChanged, this, &SonicMorphDockWidget::onPresetSelectionChanged);
	connect(applyPresetBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onApplyPresetClicked);
	connect(savePresetBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onSavePresetClicked);
	connect(deletePresetBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onDeletePresetClicked);
	connect(copyObsRawLookBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onCopyObsRawLookClicked);
	connect(copyObsRawBurstBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onCopyObsRawBurstClicked);
	connect(copyCSharpLookBtn_, &QPushButton::clicked, this, &SonicMorphDockWidget::onCopyCSharpLookClicked);

	return page;
}

void SonicMorphDockWidget::showEvent(QShowEvent *event)
{
	QWidget::showEvent(event);
	refreshAll();
	if (telemetryTimer_ && !telemetryTimer_->isActive())
		telemetryTimer_->start();
}

void SonicMorphDockWidget::hideEvent(QHideEvent *event)
{
	if (telemetryTimer_ && telemetryTimer_->isActive())
		telemetryTimer_->stop();
	QWidget::hideEvent(event);
}

void SonicMorphDockWidget::dragEnterEvent(QDragEnterEvent *event)
{
	if (event && event->mimeData() && event->mimeData()->hasUrls()) {
		const QList<QUrl> urls = event->mimeData()->urls();
		for (const QUrl &url : urls) {
			if (url.isLocalFile() && LogoDropZone::isSupportedImageFile(url.toLocalFile())) {
				event->acceptProposedAction();
				return;
			}
		}
	}
	QWidget::dragEnterEvent(event);
}

void SonicMorphDockWidget::dropEvent(QDropEvent *event)
{
	if (event && event->mimeData() && event->mimeData()->hasUrls()) {
		const QList<QUrl> urls = event->mimeData()->urls();
		for (const QUrl &url : urls) {
			if (url.isLocalFile() && LogoDropZone::isSupportedImageFile(url.toLocalFile())) {
				event->acceptProposedAction();
				onLogoFileSelected(url.toLocalFile());
				return;
			}
		}
	}
	QWidget::dropEvent(event);
}

void SonicMorphDockWidget::refreshAll()
{
	const QString current = sourceCombo_ ? sourceCombo_->currentText() : QString();
	refreshSourceList(current);
	refreshAudioSourceList();
	refreshPresetList();

	const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName());
	if (snap) {
		hasActiveSource_ = true;
		noSourceHintLabel_->setVisible(false);
		setControlsEnabled(true);
		syncUiFromSnapshot(*snap);
	} else {
		hasActiveSource_ = false;
		noSourceHintLabel_->setVisible(true);
		setControlsEnabled(false);
	}
}

void SonicMorphDockWidget::onExternalSourceChanged(const QString &sourceName)
{
	const QString currentSelection = sourceCombo_ ? sourceCombo_->currentText() : QString();
	refreshSourceList(currentSelection.isEmpty() ? sourceName : currentSelection);
	if (sourceName.isEmpty())
		refreshAudioSourceList();
	refreshPresetList();

	const std::string target = currentSourceName();
	if (!sourceName.isEmpty() && !target.empty() && sourceName.toStdString() != target) {
		// Another SonicMorph source changed; still update source list but don't overwrite current view
		return;
	}

	const auto snap = SonicSourceRegistry::instance().get_snapshot(target);
	if (snap) {
		hasActiveSource_ = true;
		noSourceHintLabel_->setVisible(false);
		setControlsEnabled(true);
		syncUiFromSnapshot(*snap);
	} else {
		hasActiveSource_ = false;
		noSourceHintLabel_->setVisible(true);
		setControlsEnabled(false);
	}
}

void SonicMorphDockWidget::refreshSourceList(const QString &preferredName)
{
	if (!sourceCombo_)
		return;
	ScopedBoolGuard guard(updatingUi_);

	const std::vector<std::string> names = SonicSourceRegistry::instance().list_source_names();
	const QString desired = preferredName.isEmpty() ? sourceCombo_->currentText() : preferredName;

	sourceCombo_->clear();
	for (const std::string &name : names) {
		sourceCombo_->addItem(QString::fromStdString(name));
	}

	if (!desired.isEmpty()) {
		const int idx = sourceCombo_->findText(desired);
		if (idx >= 0)
			sourceCombo_->setCurrentIndex(idx);
	}
	if (sourceCombo_->count() > 0 && sourceCombo_->currentIndex() < 0)
		sourceCombo_->setCurrentIndex(0);
}

void SonicMorphDockWidget::refreshAudioSourceList()
{
	if (!audioSourceCombo_)
		return;
	ScopedBoolGuard guard(updatingUi_);

	struct AudioEnumContext {
		std::vector<std::pair<std::string, std::string>> sources; // {name, uuid}
	};

	AudioEnumContext ctx;
	obs_enum_sources(
		[](void *param, obs_source_t *src) -> bool {
			if (!src)
				return true;
			if ((obs_source_get_output_flags(src) & OBS_SOURCE_AUDIO) == 0)
				return true;
			const char *name = obs_source_get_name(src);
			const char *uuid = obs_source_get_uuid(src);
			if (name && *name && uuid && *uuid) {
				auto *c = static_cast<AudioEnumContext *>(param);
				c->sources.emplace_back(name, uuid);
			}
			return true;
		},
		&ctx);

	std::sort(ctx.sources.begin(), ctx.sources.end(),
		  [](const auto &a, const auto &b) { return a.first < b.first; });

	const QString prevUuid = audioSourceCombo_->currentData().toString();
	audioSourceCombo_->clear();
	audioSourceCombo_->addItem(QString::fromUtf8(obs_module_text("SonicMorph.AudioSource.MasterMix")), QString());

	for (const auto &entry : ctx.sources) {
		audioSourceCombo_->addItem(QString::fromStdString(entry.first), QString::fromStdString(entry.second));
	}

	const int idx = audioSourceCombo_->findData(prevUuid);
	audioSourceCombo_->setCurrentIndex(idx >= 0 ? idx : 0);
}

void SonicMorphDockWidget::refreshPresetList(const QString &preferredPreset)
{
	if (!presetCombo_)
		return;
	ScopedBoolGuard guard(updatingUi_);

	const QString desired = preferredPreset.isEmpty() ? presetCombo_->currentData(Qt::UserRole).toString()
							  : preferredPreset;
	const std::vector<NamedPreset> presets = SonicSourceRegistry::instance().all_presets();

	presetCombo_->clear();
	for (const NamedPreset &p : presets) {
		const QString rawName = QString::fromStdString(p.name);
		const QString label = p.builtin ? rawName : rawName + QStringLiteral(" (Custom)");
		presetCombo_->addItem(label);
		const int row = presetCombo_->count() - 1;
		presetCombo_->setItemData(row, rawName, Qt::UserRole);
		presetCombo_->setItemData(row, p.builtin, Qt::UserRole + 1);
	}

	int idx = -1;
	for (int i = 0; i < presetCombo_->count(); ++i) {
		if (presetCombo_->itemData(i, Qt::UserRole).toString() == desired) {
			idx = i;
			break;
		}
	}
	if (idx >= 0)
		presetCombo_->setCurrentIndex(idx);
	else if (presetCombo_->count() > 0)
		presetCombo_->setCurrentIndex(0);

	const bool isBuiltin =
		presetCombo_->currentIndex() >= 0 && presetCombo_->currentData(Qt::UserRole + 1).toBool();
	if (deletePresetBtn_)
		deletePresetBtn_->setEnabled(hasActiveSource_ && presetCombo_->count() > 0 && !isBuiltin);
}

void SonicMorphDockWidget::setControlsEnabled(bool enabled)
{
	if (tabs_)
		tabs_->setEnabled(enabled);
}

void SonicMorphDockWidget::updateColorSwatchButton(QPushButton *btn, const ColorRgba &color)
{
	if (!btn)
		return;
	const std::string hex = format_hex_color(color, false);
	const float luma = 0.299f * color.r + 0.587f * color.g + 0.114f * color.b;
	const QString textColor = luma > 0.55f ? QStringLiteral("#111111") : QStringLiteral("#FFFFFF");
	btn->setText(QString::fromStdString(hex));
	btn->setStyleSheet(QStringLiteral(
				   "QPushButton { background-color: %1; color: %2; font-weight: bold; "
				   "border: 1px solid rgba(255,255,255,80); border-radius: 4px; padding: 4px 6px; }")
				   .arg(QString::fromStdString(hex), textColor));
}

void SonicMorphDockWidget::syncUiFromSnapshot(const SonicSourceSnapshot &snap)
{
	ScopedBoolGuard guard(updatingUi_);
	cachedConfig_ = snap.config;
	const SonicConfig &cfg = snap.config;

	// Live tab
	for (int i = 0; i < 5; ++i) {
		if (modeButtons_[static_cast<size_t>(i)])
			modeButtons_[static_cast<size_t>(i)]->setChecked(static_cast<int>(cfg.visualMode) == i);
	}
	set_check_safe(autoMorphCheck_, cfg.autoMorph);
	const int morphSec = static_cast<int>(std::lround(cfg.morphIntervalSec));
	set_slider_if_idle(morphIntervalSlider_, std::clamp(morphSec, 5, 120));
	morphIntervalValueLabel_->setText(QStringLiteral("%1 s").arg(morphSec));

	// Graphics tab
	set_combo_index_safe(paletteCombo_, paletteCombo_->findData(static_cast<int>(cfg.palettePreset)));
	updateColorSwatchButton(primaryColorBtn_, cfg.primaryColor);
	updateColorSwatchButton(secondaryColorBtn_, cfg.secondaryColor);
	updateColorSwatchButton(accentColorBtn_, cfg.accentColor);
	set_check_safe(autoHueDriftCheck_, cfg.autoHueDrift);

	logoDropZone_->setLogoPath(QString::fromStdString(cfg.logoPath));
	clearLogoBtn_->setEnabled(!cfg.logoPath.empty());

	const int logoScalePct = static_cast<int>(std::lround(cfg.logoScale * 100.0f));
	set_slider_if_idle(logoScaleSlider_, std::clamp(logoScalePct, 5, 150));
	logoScaleValueLabel_->setText(QStringLiteral("%1%").arg(logoScalePct));

	const int logoOpacityPct = static_cast<int>(std::lround(cfg.logoOpacity * 100.0f));
	set_slider_if_idle(logoOpacitySlider_, std::clamp(logoOpacityPct, 0, 100));
	logoOpacityValueLabel_->setText(QStringLiteral("%1%").arg(logoOpacityPct));

	const int logoGlowPct = static_cast<int>(std::lround(cfg.logoGlowIntensity * 100.0f));
	set_slider_if_idle(logoGlowSlider_, std::clamp(logoGlowPct, 0, 200));
	logoGlowValueLabel_->setText(QStringLiteral("%1%").arg(logoGlowPct));

	if (std::fabs(logoOffsetXSpin_->value() - static_cast<double>(cfg.logoOffsetX)) > 0.005)
		logoOffsetXSpin_->setValue(static_cast<double>(cfg.logoOffsetX));
	if (std::fabs(logoOffsetYSpin_->value() - static_cast<double>(cfg.logoOffsetY)) > 0.005)
		logoOffsetYSpin_->setValue(static_cast<double>(cfg.logoOffsetY));

	set_combo_index_safe(logoReactCombo_, logoReactCombo_->findData(static_cast<int>(cfg.logoReactMode)));
	set_combo_index_safe(logoBlendCombo_, logoBlendCombo_->findData(static_cast<int>(cfg.logoBlendMode)));
	set_combo_index_safe(shapeModeCombo_, shapeModeCombo_->findData(static_cast<int>(cfg.shapeMode)));
	set_combo_index_safe(shapeTypeCombo_, shapeTypeCombo_->findData(static_cast<int>(cfg.shapeType)));

	const int shapeScalePct = static_cast<int>(std::lround(cfg.shapeScale * 100.0f));
	set_slider_if_idle(shapeScaleSlider_, std::clamp(shapeScalePct, 5, 150));
	shapeScaleValueLabel_->setText(QStringLiteral("%1%").arg(shapeScalePct));

	const int shapeGlowPct = static_cast<int>(std::lround(cfg.shapeGlow * 100.0f));
	set_slider_if_idle(shapeGlowSlider_, std::clamp(shapeGlowPct, 0, 200));
	shapeGlowValueLabel_->setText(QStringLiteral("%1%").arg(shapeGlowPct));

	// Audio & GPU tab
	const QString uuidQ = QString::fromStdString(cfg.audioSourceUuid);
	int audioIdx = audioSourceCombo_->findData(uuidQ);
	if (audioIdx < 0 && !uuidQ.isEmpty()) {
		audioSourceCombo_->addItem(uuidQ, uuidQ);
		audioIdx = audioSourceCombo_->count() - 1;
	}
	set_combo_index_safe(audioSourceCombo_, audioIdx >= 0 ? audioIdx : 0);
	mixTrackCombo_->setEnabled(cfg.audioSourceUuid.empty());
	followVolumeCheck_->setEnabled(!cfg.audioSourceUuid.empty());
	set_combo_index_safe(mixTrackCombo_, mixTrackCombo_->findData(std::clamp(cfg.mixTrack, 0, 5)));
	set_check_safe(followVolumeCheck_, cfg.followSourceVolume);

	const int sensInt = static_cast<int>(std::lround(cfg.sensitivity * 100.0f));
	set_slider_if_idle(sensitivitySlider_, std::clamp(sensInt, 10, 400));
	sensitivityValueLabel_->setText(QString::number(static_cast<double>(cfg.sensitivity), 'f', 2) +
					QStringLiteral("x"));

	const int bassInt = static_cast<int>(std::lround(cfg.bassBoost * 100.0f));
	set_slider_if_idle(bassBoostSlider_, std::clamp(bassInt, 0, 300));
	bassBoostValueLabel_->setText(QString::number(static_cast<double>(cfg.bassBoost), 'f', 2) +
				      QStringLiteral("x"));

	const int smoothPct = static_cast<int>(std::lround(cfg.smoothing * 100.0f));
	set_slider_if_idle(smoothingSlider_, std::clamp(smoothPct, 0, 98));
	smoothingValueLabel_->setText(QStringLiteral("%1%").arg(smoothPct));

	const int speedInt = static_cast<int>(std::lround(cfg.motionSpeed * 100.0f));
	set_slider_if_idle(motionSpeedSlider_, std::clamp(speedInt, 10, 300));
	motionSpeedValueLabel_->setText(QString::number(static_cast<double>(cfg.motionSpeed), 'f', 2) +
					QStringLiteral("x"));

	const int fbPct = static_cast<int>(std::lround(cfg.feedbackStrength * 100.0f));
	set_slider_if_idle(feedbackSlider_, std::clamp(fbPct, 0, 92));
	feedbackValueLabel_->setText(QStringLiteral("%1%").arg(fbPct));

	const int bgPct = static_cast<int>(std::lround(cfg.bgOpacity * 100.0f));
	set_slider_if_idle(bgOpacitySlider_, std::clamp(bgPct, 0, 100));
	bgOpacityValueLabel_->setText(QStringLiteral("%1%").arg(bgPct));

	int scaleIdx = 1; // 75%
	if (cfg.renderScale <= 0.60f)
		scaleIdx = 0;
	else if (cfg.renderScale >= 0.90f)
		scaleIdx = 2;
	set_combo_index_safe(renderScaleCombo_, scaleIdx);
	set_check_safe(hdr16fCheck_, cfg.hdr16f);
	set_check_safe(rtxLowLoadCheck_, cfg.rtxLowLoadMode);

	// Presets tab selection match
	if (!cfg.activePreset.empty()) {
		const QString activeQ = QString::fromStdString(cfg.activePreset);
		for (int i = 0; i < presetCombo_->count(); ++i) {
			if (presetCombo_->itemData(i, Qt::UserRole).toString() == activeQ) {
				set_combo_index_safe(presetCombo_, i);
				break;
			}
		}
	}
	const bool isBuiltin =
		presetCombo_->currentIndex() >= 0 && presetCombo_->currentData(Qt::UserRole + 1).toBool();
	deletePresetBtn_->setEnabled(hasActiveSource_ && presetCombo_->count() > 0 && !isBuiltin);
}

std::string SonicMorphDockWidget::currentSourceName() const
{
	if (!sourceCombo_ || sourceCombo_->count() == 0)
		return {};
	return sourceCombo_->currentText().toStdString();
}

void SonicMorphDockWidget::applyConfigChange(const std::function<void(SonicConfig &)> &mutator)
{
	if (updatingUi_ || !hasActiveSource_)
		return;
	SonicSourceRegistry::instance().apply_config_update(
		currentSourceName(),
		[&](SonicConfig &cfg) {
			mutator(cfg);
			cfg.clamp();
			cachedConfig_ = cfg;
		},
		nullptr);
}

void SonicMorphDockWidget::showClipboardToast(const QString &message)
{
	if (!clipboardToastLabel_)
		return;
	clipboardToastLabel_->setText(message);
	if (toastTimer_)
		toastTimer_->start(kToastDurationMs);
}

// ============================================================================
// Telemetry Slot (15 Hz strictly while visible)
// ============================================================================

void SonicMorphDockWidget::onTelemetryTick()
{
	if (!isVisible()) {
		if (telemetryTimer_)
			telemetryTimer_->stop();
		return;
	}

	const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName());
	if (!snap) {
		bassMeter_->setValue(0);
		midMeter_->setValue(0);
		highMeter_->setValue(0);
		beatMeter_->setValue(0);
		return;
	}

	const SonicSourceTelemetry &tel = snap->telemetry;
	auto toPct = [](float v) { return std::clamp(static_cast<int>(std::lround(v * 100.0f)), 0, 100); };

	bassMeter_->setValue(toPct(tel.bass));
	midMeter_->setValue(toPct(tel.mid));
	highMeter_->setValue(toPct(tel.high));
	beatMeter_->setValue(toPct(tel.beatPulse));

	const VisualMode modeA = static_cast<VisualMode>(
		std::clamp(tel.activeModeA, 0, static_cast<int>(VisualMode::Count) - 1));
	const VisualMode modeB = static_cast<VisualMode>(
		std::clamp(tel.activeModeB, 0, static_cast<int>(VisualMode::Count) - 1));

	if (tel.modeBlend > 0.01f && tel.modeBlend < 0.99f && modeA != modeB) {
		const int pct = std::clamp(static_cast<int>(std::lround(tel.modeBlend * 100.0f)), 0, 100);
		activeModeStatusLabel_->setText(
			QStringLiteral("%1 -> %2 (%3%)").arg(mode_display_name(modeA), mode_display_name(modeB)).arg(pct));
	} else {
		const VisualMode shown = tel.modeBlend >= 0.99f ? modeB : modeA;
		activeModeStatusLabel_->setText(mode_display_name(shown));
	}
}

// ============================================================================
// Header & Tab 1 Slots
// ============================================================================

void SonicMorphDockWidget::onTargetSourceChanged(int index)
{
	(void)index;
	if (updatingUi_)
		return;
	const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName());
	if (snap) {
		hasActiveSource_ = true;
		noSourceHintLabel_->setVisible(false);
		setControlsEnabled(true);
		syncUiFromSnapshot(*snap);
	} else {
		hasActiveSource_ = false;
		noSourceHintLabel_->setVisible(true);
		setControlsEnabled(false);
	}
}

void SonicMorphDockWidget::onRefreshSourcesClicked()
{
	refreshAll();
}

void SonicMorphDockWidget::onVisualModeClicked(int modeIndex)
{
	if (updatingUi_ || !hasActiveSource_)
		return;
	if (modeIndex < 0 || modeIndex >= static_cast<int>(VisualMode::Count))
		return;

	{
		ScopedBoolGuard guard(updatingUi_);
		for (int i = 0; i < 5; ++i) {
			if (modeButtons_[static_cast<size_t>(i)])
				modeButtons_[static_cast<size_t>(i)]->setChecked(i == modeIndex);
		}
	}

	const VisualMode targetMode = static_cast<VisualMode>(modeIndex);
	SonicSourceRegistry::instance().force_next_mode(currentSourceName(), targetMode,
							cachedConfig_.morphTransitionSec, nullptr);
}

void SonicMorphDockWidget::onAutoMorphToggled(bool checked)
{
	applyConfigChange([checked](SonicConfig &cfg) { cfg.autoMorph = checked; });
}

void SonicMorphDockWidget::onMorphIntervalChanged(int value)
{
	morphIntervalValueLabel_->setText(QStringLiteral("%1 s").arg(value));
	applyConfigChange([value](SonicConfig &cfg) { cfg.morphIntervalSec = static_cast<float>(value); });
}

void SonicMorphDockWidget::onMorphNowClicked()
{
	if (!hasActiveSource_)
		return;
	SonicSourceRegistry::instance().force_next_mode(currentSourceName(), std::nullopt,
							cachedConfig_.morphTransitionSec, nullptr);
}

void SonicMorphDockWidget::onRandomizeClicked()
{
	if (!hasActiveSource_)
		return;
	SonicSourceRegistry::instance().randomize(currentSourceName(), nullptr);
	if (const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName()))
		syncUiFromSnapshot(*snap);
}

void SonicMorphDockWidget::onBurstClicked(int burstTypeValue)
{
	if (!hasActiveSource_)
		return;
	BurstRequest burst{};
	burst.type = static_cast<BurstType>(burstTypeValue);
	burst.color = cachedConfig_.primaryColor;
	burst.useCustomColor = false;
	burst.intensity = 1.0f;
	burst.durationSec = 0.85f;
	SonicSourceRegistry::instance().trigger_burst(currentSourceName(), burst, nullptr);
}

// ============================================================================
// Tab 2: Graphics Slots
// ============================================================================

void SonicMorphDockWidget::onPaletteChanged(int index)
{
	if (updatingUi_ || !hasActiveSource_ || index < 0)
		return;
	const auto preset = static_cast<PalettePreset>(paletteCombo_->itemData(index).toInt());
	applyConfigChange([preset](SonicConfig &cfg) { apply_palette_to_config(cfg, preset); });
	if (const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName()))
		syncUiFromSnapshot(*snap);
}

void SonicMorphDockWidget::onPickColorClicked(int slotIndex)
{
	if (!hasActiveSource_)
		return;

	ColorRgba initial = cachedConfig_.primaryColor;
	if (slotIndex == 1)
		initial = cachedConfig_.secondaryColor;
	else if (slotIndex == 2)
		initial = cachedConfig_.accentColor;

	const QColor chosen =
		QColorDialog::getColor(to_qcolor(initial), this,
				       QString::fromUtf8(obs_module_text("SonicMorph.Dock.PickColorTitle")));
	if (!chosen.isValid())
		return;

	const ColorRgba rgba = from_qcolor(chosen);
	applyConfigChange([slotIndex, rgba](SonicConfig &cfg) {
		cfg.palettePreset = PalettePreset::Custom;
		if (slotIndex == 0)
			cfg.primaryColor = rgba;
		else if (slotIndex == 1)
			cfg.secondaryColor = rgba;
		else
			cfg.accentColor = rgba;
	});
	if (const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName()))
		syncUiFromSnapshot(*snap);
}

void SonicMorphDockWidget::onAutoHueDriftToggled(bool checked)
{
	applyConfigChange([checked](SonicConfig &cfg) { cfg.autoHueDrift = checked; });
}

void SonicMorphDockWidget::onLogoFileSelected(const QString &path)
{
	if (!hasActiveSource_ || path.isEmpty())
		return;
	const std::string utf8Path = path.toStdString();
	applyConfigChange([&utf8Path](SonicConfig &cfg) { cfg.logoPath = utf8Path; });
	logoDropZone_->setLogoPath(path);
	clearLogoBtn_->setEnabled(true);
}

void SonicMorphDockWidget::onBrowseLogoClicked()
{
	if (!hasActiveSource_)
		return;
	const QString startDir =
		cachedConfig_.logoPath.empty() ? QString() : QFileInfo(QString::fromStdString(cachedConfig_.logoPath)).absolutePath();
	const QString selected = QFileDialog::getOpenFileName(
		this, QString::fromUtf8(obs_module_text("SonicMorph.Dock.SelectLogoTitle")), startDir,
		QStringLiteral("Images (*.png *.webp *.jpg *.jpeg *.bmp *.tga);;All Files (*)"));
	if (!selected.isEmpty())
		onLogoFileSelected(selected);
}

void SonicMorphDockWidget::onClearLogoClicked()
{
	if (!hasActiveSource_)
		return;
	applyConfigChange([](SonicConfig &cfg) { cfg.logoPath.clear(); });
	logoDropZone_->setLogoPath(QString());
	clearLogoBtn_->setEnabled(false);
}

void SonicMorphDockWidget::onLogoScaleChanged(int value)
{
	logoScaleValueLabel_->setText(QStringLiteral("%1%").arg(value));
	applyConfigChange([value](SonicConfig &cfg) { cfg.logoScale = static_cast<float>(value) / 100.0f; });
}

void SonicMorphDockWidget::onLogoOpacityChanged(int value)
{
	logoOpacityValueLabel_->setText(QStringLiteral("%1%").arg(value));
	applyConfigChange([value](SonicConfig &cfg) { cfg.logoOpacity = static_cast<float>(value) / 100.0f; });
}

void SonicMorphDockWidget::onLogoGlowChanged(int value)
{
	logoGlowValueLabel_->setText(QStringLiteral("%1%").arg(value));
	applyConfigChange([value](SonicConfig &cfg) { cfg.logoGlowIntensity = static_cast<float>(value) / 100.0f; });
}

void SonicMorphDockWidget::onLogoOffsetXChanged(double value)
{
	applyConfigChange([value](SonicConfig &cfg) { cfg.logoOffsetX = static_cast<float>(value); });
}

void SonicMorphDockWidget::onLogoOffsetYChanged(double value)
{
	applyConfigChange([value](SonicConfig &cfg) { cfg.logoOffsetY = static_cast<float>(value); });
}

void SonicMorphDockWidget::onLogoReactModeChanged(int index)
{
	if (updatingUi_ || index < 0)
		return;
	const auto mode = static_cast<LogoReactMode>(logoReactCombo_->itemData(index).toInt());
	applyConfigChange([mode](SonicConfig &cfg) { cfg.logoReactMode = mode; });
}

void SonicMorphDockWidget::onLogoBlendModeChanged(int index)
{
	if (updatingUi_ || index < 0)
		return;
	const auto mode = static_cast<LogoBlendMode>(logoBlendCombo_->itemData(index).toInt());
	applyConfigChange([mode](SonicConfig &cfg) { cfg.logoBlendMode = mode; });
}

void SonicMorphDockWidget::onShapeModeChanged(int index)
{
	if (updatingUi_ || index < 0)
		return;
	const auto mode = static_cast<ShapeMode>(shapeModeCombo_->itemData(index).toInt());
	applyConfigChange([mode](SonicConfig &cfg) { cfg.shapeMode = mode; });
}

void SonicMorphDockWidget::onShapeTypeChanged(int index)
{
	if (updatingUi_ || index < 0)
		return;
	const auto type = static_cast<ShapeType>(shapeTypeCombo_->itemData(index).toInt());
	applyConfigChange([type](SonicConfig &cfg) { cfg.shapeType = type; });
}

void SonicMorphDockWidget::onShapeScaleChanged(int value)
{
	shapeScaleValueLabel_->setText(QStringLiteral("%1%").arg(value));
	applyConfigChange([value](SonicConfig &cfg) { cfg.shapeScale = static_cast<float>(value) / 100.0f; });
}

void SonicMorphDockWidget::onShapeGlowChanged(int value)
{
	shapeGlowValueLabel_->setText(QStringLiteral("%1%").arg(value));
	applyConfigChange([value](SonicConfig &cfg) { cfg.shapeGlow = static_cast<float>(value) / 100.0f; });
}

// ============================================================================
// Tab 3: Audio & GPU Slots
// ============================================================================

void SonicMorphDockWidget::onAudioSourceChanged(int index)
{
	if (updatingUi_ || index < 0)
		return;
	const std::string uuid = audioSourceCombo_->itemData(index).toString().toStdString();
	mixTrackCombo_->setEnabled(uuid.empty());
	followVolumeCheck_->setEnabled(!uuid.empty());
	applyConfigChange([&uuid](SonicConfig &cfg) { cfg.audioSourceUuid = uuid; });
}

void SonicMorphDockWidget::onRefreshAudioSourcesClicked()
{
	refreshAudioSourceList();
	if (const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName()))
		syncUiFromSnapshot(*snap);
}

void SonicMorphDockWidget::onMixTrackChanged(int index)
{
	if (updatingUi_ || index < 0)
		return;
	const int track = mixTrackCombo_->itemData(index).toInt();
	applyConfigChange([track](SonicConfig &cfg) { cfg.mixTrack = track; });
}

void SonicMorphDockWidget::onFollowVolumeToggled(bool checked)
{
	applyConfigChange([checked](SonicConfig &cfg) { cfg.followSourceVolume = checked; });
}

void SonicMorphDockWidget::onSensitivityChanged(int value)
{
	const float f = static_cast<float>(value) / 100.0f;
	sensitivityValueLabel_->setText(QString::number(static_cast<double>(f), 'f', 2) + QStringLiteral("x"));
	applyConfigChange([f](SonicConfig &cfg) { cfg.sensitivity = f; });
}

void SonicMorphDockWidget::onBassBoostChanged(int value)
{
	const float f = static_cast<float>(value) / 100.0f;
	bassBoostValueLabel_->setText(QString::number(static_cast<double>(f), 'f', 2) + QStringLiteral("x"));
	applyConfigChange([f](SonicConfig &cfg) { cfg.bassBoost = f; });
}

void SonicMorphDockWidget::onSmoothingChanged(int value)
{
	smoothingValueLabel_->setText(QStringLiteral("%1%").arg(value));
	applyConfigChange([value](SonicConfig &cfg) { cfg.smoothing = static_cast<float>(value) / 100.0f; });
}

void SonicMorphDockWidget::onMotionSpeedChanged(int value)
{
	const float f = static_cast<float>(value) / 100.0f;
	motionSpeedValueLabel_->setText(QString::number(static_cast<double>(f), 'f', 2) + QStringLiteral("x"));
	applyConfigChange([f](SonicConfig &cfg) { cfg.motionSpeed = f; });
}

void SonicMorphDockWidget::onFeedbackStrengthChanged(int value)
{
	feedbackValueLabel_->setText(QStringLiteral("%1%").arg(value));
	applyConfigChange([value](SonicConfig &cfg) { cfg.feedbackStrength = static_cast<float>(value) / 100.0f; });
}

void SonicMorphDockWidget::onBgOpacityChanged(int value)
{
	bgOpacityValueLabel_->setText(QStringLiteral("%1%").arg(value));
	applyConfigChange([value](SonicConfig &cfg) { cfg.bgOpacity = static_cast<float>(value) / 100.0f; });
}

void SonicMorphDockWidget::onRenderScaleChanged(int index)
{
	if (updatingUi_ || index < 0)
		return;
	const float scale = static_cast<float>(renderScaleCombo_->itemData(index).toDouble());
	applyConfigChange([scale](SonicConfig &cfg) { cfg.renderScale = scale; });
}

void SonicMorphDockWidget::onHdr16fToggled(bool checked)
{
	applyConfigChange([checked](SonicConfig &cfg) { cfg.hdr16f = checked; });
}

void SonicMorphDockWidget::onRtxLowLoadToggled(bool checked)
{
	applyConfigChange([checked](SonicConfig &cfg) { cfg.rtxLowLoadMode = checked; });
}

// ============================================================================
// Tab 4: Presets & Streamer.bot Copy Slots
// ============================================================================

void SonicMorphDockWidget::onPresetSelectionChanged(int index)
{
	if (updatingUi_ || !deletePresetBtn_)
		return;
	const bool isBuiltin = index >= 0 && presetCombo_->itemData(index, Qt::UserRole + 1).toBool();
	deletePresetBtn_->setEnabled(hasActiveSource_ && index >= 0 && !isBuiltin);
}

void SonicMorphDockWidget::onApplyPresetClicked()
{
	if (!hasActiveSource_ || presetCombo_->currentIndex() < 0)
		return;
	const std::string presetName = presetCombo_->currentData(Qt::UserRole).toString().toStdString();
	if (presetName.empty())
		return;

	SonicSourceRegistry::instance().apply_preset(currentSourceName(), presetName, nullptr);
	if (const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName()))
		syncUiFromSnapshot(*snap);
}

void SonicMorphDockWidget::onSavePresetClicked()
{
	if (!hasActiveSource_)
		return;

	const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName());
	if (!snap)
		return;

	bool ok = false;
	const QString name =
		QInputDialog::getText(this, QString::fromUtf8(obs_module_text("SonicMorph.Dock.SavePresetTitle")),
				      QString::fromUtf8(obs_module_text("SonicMorph.Dock.SavePresetPrompt")),
				      QLineEdit::Normal, QString(), &ok)
			.trimmed();
	if (!ok || name.isEmpty())
		return;

	const std::string stdName = name.toStdString();
	const auto presets = SonicSourceRegistry::instance().all_presets();
	if (const auto existing = find_preset_by_name(presets, stdName); existing && existing->builtin) {
		showClipboardToast(QString::fromUtf8(obs_module_text("SonicMorph.Dock.PresetBuiltinError")));
		return;
	}

	SonicConfig toSave = snap->config;
	toSave.activePreset = stdName;
	if (SonicSourceRegistry::instance().save_user_preset(stdName, toSave)) {
		applyConfigChange([&stdName](SonicConfig &cfg) { cfg.activePreset = stdName; });
		refreshPresetList(name);
		showClipboardToast(QString::fromUtf8(obs_module_text("SonicMorph.Dock.PresetSaved")));
	}
}

void SonicMorphDockWidget::onDeletePresetClicked()
{
	if (!hasActiveSource_ || presetCombo_->currentIndex() < 0)
		return;
	const bool isBuiltin = presetCombo_->currentData(Qt::UserRole + 1).toBool();
	if (isBuiltin)
		return;

	const std::string presetName = presetCombo_->currentData(Qt::UserRole).toString().toStdString();
	if (SonicSourceRegistry::instance().delete_user_preset(presetName)) {
		refreshPresetList();
		showClipboardToast(QString::fromUtf8(obs_module_text("SonicMorph.Dock.PresetDeleted")));
	}
}

bool SonicMorphDockWidget::snapshotMatchesPreset(const SonicConfig &cfg, const NamedPreset &preset)
{
	const SonicConfig &p = preset.config;
	return cfg.visualMode == p.visualMode && cfg.palettePreset == p.palettePreset &&
	       colors_close(cfg.primaryColor, p.primaryColor) && colors_close(cfg.secondaryColor, p.secondaryColor) &&
	       colors_close(cfg.accentColor, p.accentColor) && cfg.shapeMode == p.shapeMode &&
	       cfg.shapeType == p.shapeType;
}

std::string SonicMorphDockWidget::buildObsRawLookJson(const SonicSourceSnapshot &snap, bool matchedPreset)
{
	const std::string srcEsc = json_escape(snap.sourceName);
	const SonicConfig &cfg = snap.config;

	if (matchedPreset && !cfg.activePreset.empty()) {
		std::ostringstream oss;
		oss << "{\n"
		    << "  \"requestType\": \"CallVendorRequest\",\n"
		    << "  \"requestData\": {\n"
		    << "    \"vendorName\": \"" << kVendorName << "\",\n"
		    << "    \"requestType\": \"SetPreset\",\n"
		    << "    \"requestData\": {\n"
		    << "      \"sourceName\": \"" << srcEsc << "\",\n"
		    << "      \"preset\": \"" << json_escape(cfg.activePreset) << "\"\n"
		    << "    }\n"
		    << "  }\n"
		    << "}";
		return oss.str();
	}

	std::ostringstream oss;
	oss << "{\n"
	    << "  \"haltOnFailure\": false,\n"
	    << "  \"executionType\": 0,\n"
	    << "  \"requests\": [\n"
	    << "    {\n"
	    << "      \"requestType\": \"CallVendorRequest\",\n"
	    << "      \"requestData\": {\n"
	    << "        \"vendorName\": \"" << kVendorName << "\",\n"
	    << "        \"requestType\": \"SetMode\",\n"
	    << "        \"requestData\": {\n"
	    << "          \"sourceName\": \"" << srcEsc << "\",\n"
	    << "          \"mode\": \"" << visual_mode_to_id(cfg.visualMode) << "\",\n"
	    << "          \"transitionMs\": "
	    << static_cast<long long>(std::llround(cfg.morphTransitionSec * 1000.0f)) << "\n"
	    << "        }\n"
	    << "      }\n"
	    << "    },\n"
	    << "    {\n"
	    << "      \"requestType\": \"CallVendorRequest\",\n"
	    << "      \"requestData\": {\n"
	    << "        \"vendorName\": \"" << kVendorName << "\",\n"
	    << "        \"requestType\": \"SetColors\",\n"
	    << "        \"requestData\": {\n"
	    << "          \"sourceName\": \"" << srcEsc << "\",\n"
	    << "          \"primary\": \"" << format_hex_color(cfg.primaryColor, false) << "\",\n"
	    << "          \"secondary\": \"" << format_hex_color(cfg.secondaryColor, false) << "\",\n"
	    << "          \"accent\": \"" << format_hex_color(cfg.accentColor, false) << "\",\n"
	    << "          \"autoHueDrift\": " << (cfg.autoHueDrift ? "true" : "false") << "\n"
	    << "        }\n"
	    << "      }\n"
	    << "    },\n"
	    << "    {\n"
	    << "      \"requestType\": \"CallVendorRequest\",\n"
	    << "      \"requestData\": {\n"
	    << "        \"vendorName\": \"" << kVendorName << "\",\n"
	    << "        \"requestType\": \"SetShape\",\n"
	    << "        \"requestData\": {\n"
	    << "          \"sourceName\": \"" << srcEsc << "\",\n"
	    << "          \"mode\": \"" << shape_mode_to_id(cfg.shapeMode) << "\",\n"
	    << "          \"type\": \"" << shape_type_to_id(cfg.shapeType) << "\",\n"
	    << "          \"scale\": " << format_float_c(cfg.shapeScale, 2) << ",\n"
	    << "          \"glow\": " << format_float_c(cfg.shapeGlow, 2) << "\n"
	    << "        }\n"
	    << "      }\n"
	    << "    }\n"
	    << "  ]\n"
	    << "}";
	return oss.str();
}

std::string SonicMorphDockWidget::buildObsRawBurstJson(const SonicSourceSnapshot &snap)
{
	std::ostringstream oss;
	oss << "{\n"
	    << "  \"requestType\": \"CallVendorRequest\",\n"
	    << "  \"requestData\": {\n"
	    << "    \"vendorName\": \"" << kVendorName << "\",\n"
	    << "    \"requestType\": \"TriggerBurst\",\n"
	    << "    \"requestData\": {\n"
	    << "      \"sourceName\": \"" << json_escape(snap.sourceName) << "\",\n"
	    << "      \"effect\": \"shockwave\",\n"
	    << "      \"color\": \"" << format_hex_color(snap.config.primaryColor, false) << "\",\n"
	    << "      \"intensity\": 1.0,\n"
	    << "      \"durationMs\": 850\n"
	    << "    }\n"
	    << "  }\n"
	    << "}";
	return oss.str();
}

std::string SonicMorphDockWidget::buildCSharpLookSnippet(const SonicSourceSnapshot &snap, bool matchedPreset)
{
	const std::string srcEsc = json_escape(snap.sourceName);
	const SonicConfig &cfg = snap.config;

	auto makeVendorInner = [&](const char *reqType, const std::string &reqBodyJson) {
		std::string inner = std::string("{\"vendorName\":\"") + kVendorName + "\",\"requestType\":\"" +
				    reqType + "\",\"requestData\":" + reqBodyJson + "}";
		return "CPH.ObsSendRaw(\"CallVendorRequest\", \"" + csharp_escape(inner) + "\", 0);";
	};

	if (matchedPreset && !cfg.activePreset.empty()) {
		const std::string body = "{\"sourceName\":\"" + srcEsc + "\",\"preset\":\"" +
					 json_escape(cfg.activePreset) + "\"}";
		return makeVendorInner("SetPreset", body);
	}

	const std::string modeBody = "{\"sourceName\":\"" + srcEsc + "\",\"mode\":\"" +
				     visual_mode_to_id(cfg.visualMode) + "\",\"transitionMs\":" +
				     std::to_string(static_cast<long long>(std::llround(cfg.morphTransitionSec * 1000.0f))) +
				     "}";
	const std::string colorBody = "{\"sourceName\":\"" + srcEsc + "\",\"primary\":\"" +
				      format_hex_color(cfg.primaryColor, false) + "\",\"secondary\":\"" +
				      format_hex_color(cfg.secondaryColor, false) + "\",\"accent\":\"" +
				      format_hex_color(cfg.accentColor, false) + "\",\"autoHueDrift\":" +
				      (cfg.autoHueDrift ? "true" : "false") + "}";
	const std::string shapeBody = "{\"sourceName\":\"" + srcEsc + "\",\"mode\":\"" +
				      shape_mode_to_id(cfg.shapeMode) + "\",\"type\":\"" +
				      shape_type_to_id(cfg.shapeType) +
				      "\",\"scale\":" + format_float_c(cfg.shapeScale, 2) +
				      ",\"glow\":" + format_float_c(cfg.shapeGlow, 2) + "}";

	return makeVendorInner("SetMode", modeBody) + "\n" + makeVendorInner("SetColors", colorBody) + "\n" +
	       makeVendorInner("SetShape", shapeBody);
}

void SonicMorphDockWidget::onCopyObsRawLookClicked()
{
	const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName());
	if (!snap)
		return;

	const auto presets = SonicSourceRegistry::instance().all_presets();
	const auto found = find_preset_by_name(presets, snap->config.activePreset);
	const bool matched = found.has_value() && snapshotMatchesPreset(snap->config, *found);

	if (QClipboard *cb = QApplication::clipboard()) {
		cb->setText(QString::fromStdString(buildObsRawLookJson(*snap, matched)));
		showClipboardToast(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Copied")));
	}
}

void SonicMorphDockWidget::onCopyObsRawBurstClicked()
{
	const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName());
	if (!snap)
		return;

	if (QClipboard *cb = QApplication::clipboard()) {
		cb->setText(QString::fromStdString(buildObsRawBurstJson(*snap)));
		showClipboardToast(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Copied")));
	}
}

void SonicMorphDockWidget::onCopyCSharpLookClicked()
{
	const auto snap = SonicSourceRegistry::instance().get_snapshot(currentSourceName());
	if (!snap)
		return;

	const auto presets = SonicSourceRegistry::instance().all_presets();
	const auto found = find_preset_by_name(presets, snap->config.activePreset);
	const bool matched = found.has_value() && snapshotMatchesPreset(snap->config, *found);

	if (QClipboard *cb = QApplication::clipboard()) {
		cb->setText(QString::fromStdString(buildCSharpLookSnippet(*snap, matched)));
		showClipboardToast(QString::fromUtf8(obs_module_text("SonicMorph.Dock.Copied")));
	}
}

// ============================================================================
// Public Dock Lifecycle API (sonicmorph_dock.hpp)
// ============================================================================

void dock_init()
{
	auto *widget = new SonicMorphDockWidget(nullptr);
	{
		std::lock_guard<std::mutex> lock(g_dockMutex);
		g_dock = widget;
	}

	SonicSourceRegistry::instance().set_change_listener(
		[](const std::string &sourceName) { dock_notify_source_changed(sourceName); });

	const bool added =
		obs_frontend_add_dock_by_id(kDockId, obs_module_text("SonicMorph.DockTitle"), widget);
	if (!added) {
		obs_log(LOG_WARNING, "Failed to register OBS dock '%s'.", kDockId);
		SonicSourceRegistry::instance().set_change_listener(nullptr);
		{
			std::lock_guard<std::mutex> lock(g_dockMutex);
			g_dock.clear();
		}
		delete widget;
	}
}

void dock_shutdown()
{
	SonicSourceRegistry::instance().set_change_listener(nullptr);
	{
		std::lock_guard<std::mutex> lock(g_dockMutex);
		g_dock.clear();
	}
	// OBS owns the widget via shared_ptr<QDockWidget>; do NOT delete it manually.
	obs_frontend_remove_dock(kDockId);
}

void dock_notify_source_changed(const std::string &sourceName)
{
	QPointer<SonicMorphDockWidget> target;
	{
		std::lock_guard<std::mutex> lock(g_dockMutex);
		target = g_dock;
	}
	if (!target)
		return;

	QMetaObject::invokeMethod(
		target.data(),
		[target, sourceName]() {
			if (target)
				target->onExternalSourceChanged(QString::fromStdString(sourceName));
		},
		Qt::QueuedConnection);
}

} // namespace sonicmorph
