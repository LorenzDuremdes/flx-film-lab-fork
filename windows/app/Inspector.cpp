#include "Inspector.h"
#include "DepthModel.h"
#include "DepthSwitch.h"
#include "PsfAtlas.h"
#include <QColorDialog>
#include <QComboBox>
#include "LensSharpness.h"
#include "LensSpot.h"
#include <QApplication>
#include <QFileDialog>
#include <QPointer>
#include <QTimer>
#include <QProgressBar>
#include <QScreen>
#include <QHash>
#include <QLocale>
#include <QMessageBox>
#include "Icons.h"

#include "AppSettings.h"
#include "CurvesView.h"
#include "Document.h"
#include "PanelChanges.h"
#include "SetupBuilder.h"
#include "Theme.h"
#include "Tooltips.h"
#include "LensHelp.h"
#include "LensBrowser.h"
#include "LensLibrary.h"
#include "Widgets.h"

#include <QCheckBox>
#include <QDoubleValidator>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QIcon>
#include <QHBoxLayout>
#include <QFrame>
#include <array>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>

namespace {


// A gradient's or a mask's row: its switch, its name, a delete button, and
// under them, while it is selected, its controls. A click on the row selects it.
class ItemRow : public QWidget
{
public:
    ItemRow(bool selected, std::function<void()> select)
        : m_select(std::move(select))
    {
        setAttribute(Qt::WA_StyledBackground);
        setObjectName(QStringLiteral("itemRow"));
        setStyleSheet(selected ? QStringLiteral("#itemRow { background: rgba(%1, %2, %3, 26); border-radius: 4px; }")
                                     .arg(theme::accent().red()).arg(theme::accent().green()).arg(theme::accent().blue())
                               : QStringLiteral("#itemRow { background: transparent; }"));
        m_layout = new QVBoxLayout(this);
        m_layout->setContentsMargins(theme::px(6), theme::px(6), theme::px(6), theme::px(6));
        m_layout->setSpacing(theme::px(4));
    }
    QVBoxLayout *layout() const { return m_layout; }

protected:
    void mousePressEvent(QMouseEvent *e) override
    {
        if (e->button() == Qt::LeftButton)
            m_select();
    }

private:
    std::function<void()> m_select;
    QVBoxLayout *m_layout;
};

QToolButton *deleteButton(const QString &help)
{
    auto *b = new QToolButton;
    b->setText(QStringLiteral("✕"));
    b->setFont(theme::panelLabel());
    b->setToolTip(help);
    b->setAutoRaise(true);
    b->setCursor(Qt::PointingHandCursor);
    b->setStyleSheet(QStringLiteral("QToolButton { color: %1; border: none; padding: 0 2px; }"
                                    "QToolButton:hover { color: %2; }")
                         .arg(theme::tertiary().name(), theme::primary().name()));
    return b;
}

// A button that adds something (a gradient, an oval, a mask), its icon
// beside its name
QPushButton *addButton(const QString &text, std::optional<icons::Icon> icon = std::nullopt)
{
    auto *b = new QPushButton(text);
    b->setFont(theme::panelSmall());
    b->setCursor(Qt::PointingHandCursor);
    if (icon) {
        b->setIcon(icons::icon(*icon));
        b->setIconSize(QSize(theme::px(14), theme::px(14)));
    }
    b->setStyleSheet(QStringLiteral("QPushButton { background: #353535; color: #d6d6d6; border: 1px solid #3e3e3e;"
                                    " border-radius: %1px; padding: %2px %3px; }"
                                    "QPushButton:hover { background: #3e3e3e; }"
                                    "QPushButton:disabled { color: #666; }")
                         .arg(theme::px(6))
                         .arg(theme::px(3))
                         .arg(theme::px(9)));
    return b;
}

// An eye, struck through while the lines are hidden: Hide Mask Lines' button
// at the end of the gradients' and the masks' buttons (the Mac's eye).
QIcon eyeIcon(bool struck, QColor colour)
{
    const int side = theme::px(14);
    const qreal dpr = 2;
    QPixmap pixmap(QSize(side, side) * dpr);
    pixmap.setDevicePixelRatio(dpr);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    const qreal s = side, line = std::max(1.2, s / 11);
    p.setPen(QPen(colour, line, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    QPainterPath lids;
    lids.moveTo(s * 0.08, s * 0.5);
    lids.quadTo(s * 0.5, s * 0.08, s * 0.92, s * 0.5);
    lids.quadTo(s * 0.5, s * 0.92, s * 0.08, s * 0.5);
    p.drawPath(lids);
    p.setBrush(colour);
    p.drawEllipse(QPointF(s / 2, s / 2), s * 0.13, s * 0.13);
    if (struck)
        p.drawLine(QPointF(s * 0.15, s * 0.85), QPointF(s * 0.85, s * 0.15));
    return QIcon(pixmap);
}

// Hide Mask Lines in the inspector: one setting, shown in both sections that
// draw lines on the picture.
QPushButton *linesButton(Document &doc, QObject *owner, std::vector<std::function<void()>> &refreshers)
{
    auto *b = addButton(QString());
    b->setCheckable(true);
    b->setStyleSheet(b->styleSheet() + QStringLiteral("QPushButton:checked { background: #5a5a5a; }"));
    QObject::connect(b, &QPushButton::clicked, owner, [&doc](bool hidden) { doc.setMaskLinesHidden(hidden); });
    refreshers.push_back([&doc, b] {
        const bool hidden = doc.maskLinesHidden();
        b->setChecked(hidden);
        b->setIcon(eyeIcon(hidden, theme::primary()));
        b->setToolTip(hidden ? QStringLiteral("Show the lines of the masks and gradients on the picture again (Ctrl+Shift+H).")
                             : QStringLiteral("Hide the lines of the masks and gradients on the picture (Ctrl+Shift+H), to see the "
                                              "print without them: they still act. Choosing one to edit shows them again."));
    });
    return b;
}

QColor tint(int r, int g, int b)
{
    return QColor(r, g, b);
}

QString filterFactor(float factor)
{
    return QStringLiteral("%1×, %2 stops").arg(factor, 0, 'f', 1).arg(std::log2(std::max(factor, 1.0f)), 0, 'f', 1);
}

// "Tessar 75 mm (1902)" -> "Tessar": a lens's name up to its focal length,
// for "The Tessar was not made for 8x10"
QString lensShortName(const QString &name)
{
    QStringList kept;
    for (const QString &word : name.split(QLatin1Char(' '), Qt::SkipEmptyParts)) {
        if (word.front().isDigit() || word.front() == QLatin1Char('('))
            break;
        kept << word;
    }
    return kept.isEmpty() ? name : kept.join(QLatin1Char(' '));
}
// A short description under the film or paper for the fork's own stocks,
// which have no maker's name to say what they are.
QString stockDescription(const std::string &stock)
{
    static const QHash<QString, QString> text = {
        {QStringLiteral("nbs_1922_ordinary_plate"),
         QStringLiteral("A glass plate (1922) sensitive only to violet and blue, so reds and greens print dark. "
                        "Read from the Bureau of Standards' survey of American plates.")},
        {QStringLiteral("nbs_1922_orthochromatic_plate"),
         QStringLiteral("A glass plate (1922) sensitive to blue and green but not to red, so reds print dark. Read from "
                        "the Bureau of Standards' survey of American plates.")},
        {QStringLiteral("nbs_1922_panchromatic_plate"),
         QStringLiteral("A glass plate (1922) sensitive to all colours, with lower green and red sensitivity than a film of "
                        "today. Read from the Bureau of Standards' survey of American plates.")},
        {QStringLiteral("autochrome_lumiere"),
         QStringLiteral("A colour plate on glass (1907) whose colours form additively in a screen of dyed starch "
                        "granules over a panchromatic emulsion. The dyes, the shares of the granules and the gradient "
                        "of the tone curve are measured; the emulsion, the compensating filter and the curve's end "
                        "points are reconstructions.")},
        {QStringLiteral("artura_iris_glossy_1920"),
         QStringLiteral("A glossy silver chloride contact paper for professionals (approx. 1920) with a warm black. "
                        "Reconstructed from its published exposure scale and maximum density (D-max).")},
        {QStringLiteral("velox_special_velvet_1920"),
         QStringLiteral("A velvet silver chloride contact paper for amateurs (approx. 1920) with a neutral black. "
                        "Reconstructed from its published exposure scale and maximum density (D-max).")},
        {QStringLiteral("albumen_gold_toned_1870"),
         QStringLiteral("A gold-toned albumen printing-out paper (approx. 1870) with a purplish-brown image and a long "
                        "exposure scale. Reconstructed from a measured characteristic curve of laboratory-made albumen "
                        "paper and the measured image colour of a gold-toned salted paper print. It opens at a higher "
                        "contrast, which stands for a negative developed to the long density range that albumen paper "
                        "needs.")},
    };
    return text.value(QString::fromStdString(stock));
}
// An error phrase such as "the depth model could not be downloaded", shown as a sentence of its own.
QString capitalised(QString text)
{
    if (!text.isEmpty())
        text[0] = text[0].toUpper();
    return text;
}
} // namespace

std::string Inspector::filmFormatKey(const Recipe &r)
{
    // the recipe's own film, which a film being chosen or hovered is already
    const ProfilePack *f = nullptr;
    try {
        f = &m_doc.packs().pack(r.filmStock);
    } catch (const std::exception &) {
    }
    return f && f->isGlassPlate() ? r.plateFormatKey() : r.filmFormat;
}

Inspector::Inspector(Document &document, QWidget *parent)
    : QScrollArea(parent), m_doc(document)
{
    // a mask chosen on the picture (its right-click menu): its row scrolled
    // into view, once the panel has rebuilt its rows for the new selection
    connect(&m_doc, &Document::focusMaskRevealed, this, [this](const std::string &id) {
        QTimer::singleShot(30, this, [this, id] {
            const auto at = m_focusMaskRows.find(id);
            if (at != m_focusMaskRows.end() && at->second)
                ensureWidgetVisible(at->second, 0, theme::px(60));
        });
    });

    m_vocabulary = appSettings().value("vocabulary").toString() == QStringLiteral("Darkroom") ? Vocabulary::Darkroom
                                                                                             : Vocabulary::Photographic;
    m_content = new QWidget;
    auto *layout = new QVBoxLayout(m_content);
    layout->setContentsMargins(theme::px(12), 0, theme::px(12), theme::px(24));
    layout->setSpacing(0);
    setWidget(m_content);
    setWidgetResizable(true);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setFixedWidth(theme::px(306));
    setFrameShape(QFrame::NoFrame);
    m_content->setAutoFillBackground(true);
    QPalette p = m_content->palette();
    p.setColor(QPalette::Window, theme::inspector());
    m_content->setPalette(p);
    viewport()->setAutoFillBackground(true);
    viewport()->setPalette(p);

    // each section as it is built, to show its count of changed settings
    const auto build = [this](InspectorPanel panel, void (Inspector::*builder)()) {
        (this->*builder)();
        const auto sections = m_content->findChildren<Section *>(Qt::FindDirectChildrenOnly);
        m_panels[size_t(panel)] = sections.isEmpty() ? nullptr : sections.last();
        if (Section *section = m_panels[size_t(panel)])
            connect(section, &Section::resetRequested, this, [this, panel] { resetPanel(panel); });
    };
    build(InspectorPanel::Crop, &Inspector::buildCrop);
    build(InspectorPanel::Lens, &Inspector::buildLens);
    build(InspectorPanel::FilmAndPaper, &Inspector::buildStocks);
    build(InspectorPanel::Exposure, &Inspector::buildExposure);
    build(InspectorPanel::Gradients, &Inspector::buildGradients);
    build(InspectorPanel::Print, &Inspector::buildPrint);
    build(InspectorPanel::ShadowsHighlights, &Inspector::buildShadowsHighlights);
    build(InspectorPanel::Colour, &Inspector::buildColour);
    build(InspectorPanel::DodgeAndBurn, &Inspector::buildMasks);
    build(InspectorPanel::BloomAndGlow, &Inspector::buildEffects);
    build(InspectorPanel::FilmCharacter, &Inspector::buildFilmCharacter);
    build(InspectorPanel::Output, &Inspector::buildOutput);
    layout->addStretch(1);
    keepOneSectionOpen(this);
    if (onePanelAtATime())
        closeAllButOneSection(this);

    connect(&m_doc, &Document::changed, this, &Inspector::refresh);
    refresh();
}

void Inspector::edit(const std::function<void(Recipe &)> &change)
{
    Recipe r = m_doc.recipe();
    change(r);
    m_doc.setRecipe(r);
}

void Inspector::refresh()
{
    for (const SpecBinding &b : m_specs) {
        const ControlSpec spec = b.spec();
        const double physical = b.physical();
        b.slider->setTitle(spec.name(m_vocabulary));
        b.slider->setRange(spec.low, spec.high);
        b.slider->setDefault(spec.fromPhysical(b.defaultPhysical()));
        b.slider->setValue(spec.fromPhysical(physical));
        b.slider->setHelp(spec.help(m_vocabulary, physical));
    }
    for (const auto &refresh : m_refreshers)
        refresh();
    showChangeCounts();
}

// What each section's count of changed settings compares with: how a new
// picture opens on this film (PanelChanges).
PanelReference Inspector::panelReference()
{
    const Recipe &r = m_doc.recipe();
    PanelReference reference;
    reference.look.recipe = startingRecipe(m_doc.packs(), r.filmStock, defaultPaperSetting());
    // the output colour space a new picture gets (Settings, Export), as Document's withDefaultOutputSpace
    const std::string space = defaultOutputColorSpace();
    const auto &spaces = m_doc.packs().outputColorSpaces();
    if (!space.empty() && std::find(spaces.begin(), spaces.end(), space) != spaces.end())
        reference.look.recipe.outputColorSpace = space;
    reference.film = startingRecipe(m_doc.packs(), defaultFilmSetting(), defaultPaperSetting()).filmStock;
    reference.lens = m_lensStart ? m_lensStart(r) : LensSimulation{};
    reference.printsOnPaper = m_doc.printsOnPaper();
    const ProfilePack *film = m_doc.filmPack();
    reference.startsOnPaper = !(film ? film->isViewedDirectly(std::nullopt) : false);
    return reference;
}

Look Inspector::currentLook()
{
    Look now;
    now.recipe = m_doc.recipe();
    now.whiteBalance = m_doc.whiteBalance();
    now.customTemperature = m_doc.customTemperature();
    now.customTint = m_doc.customTint();
    return now;
}

// Each section's count of settings that differ from how a new picture opens
// on this film (PanelChanges).
void Inspector::showChangeCounts()
{
    const auto counts = changedSettings(currentLook(), panelReference());
    for (int i = 0; i < kPanelCount; ++i)
        if (m_panels[size_t(i)])
            m_panels[size_t(i)]->setChangeCount(counts[size_t(i)]);
}

void Inspector::resetPanel(InspectorPanel panel)
{
    if (panel == InspectorPanel::FilmAndPaper) {
        m_doc.resetFilmAndPaper();
        return;
    }
    const Section *section = m_panels[size_t(panel)];
    // the step's name in Edit, "Undo Reset Film Character"
    QString title = section ? section->title() : QString();
    if (title.startsWith(QStringLiteral("The ")))
        title.remove(0, 4);
    m_doc.resetSection(QStringLiteral("Reset %1").arg(title).toStdString(),
                       ::resetPanel(currentLook(), panel, panelReference()));
}

ParamSlider *Inspector::specSlider(const std::function<ControlSpec()> &spec, std::function<double()> physical,
                                   std::function<void(double)> setPhysical, std::function<double()> defaultPhysical)
{
    const ControlSpec s = spec();
    auto *slider = new ParamSlider(s.name(m_vocabulary), s.low, s.high, 0, s.decimals, s.unit);
    const size_t index = m_specs.size();
    m_specs.push_back({slider, spec, std::move(physical), std::move(setPhysical), std::move(defaultPhysical)});
    connect(slider, &ParamSlider::valueChanged, this, [this, index](double v) {
        const SpecBinding &b = m_specs[index];
        b.setPhysical(b.spec().toPhysical(v));
    });
    return slider;
}

ParamSlider *Inspector::slider(const QString &title, double low, double high, double defaultValue, int decimals,
                               const QString &unit, double Recipe::*value, const QString &help)
{
    auto *s = new ParamSlider(title, low, high, defaultValue, decimals, unit);
    s->setHelp(help);
    connect(s, &ParamSlider::valueChanged, this, [this, value](double v) { edit([&](Recipe &r) { r.*value = v; }); });
    m_refreshers.push_back([this, s, value] { s->setValue(m_doc.recipe().*value); });
    return s;
}

ToggleRow *Inspector::toggle(const QString &title, bool Recipe::*value, const QString &help)
{
    auto *t = new ToggleRow(title);
    t->setHelp(help);
    connect(t, &ToggleRow::toggled, this, [this, value](bool on) { edit([&](Recipe &r) { r.*value = on; }); });
    m_refreshers.push_back([this, t, value] { t->setChecked(m_doc.recipe().*value); });
    return t;
}

void Inspector::buildLens()
{
    auto *section = new Section(QStringLiteral("Lens"),
        QStringLiteral("Shapes the light before it reaches the film with defocus blur, bokeh and vignetting."), false);
    section->setSubtitleHelp(tips::text(
        QStringLiteral("Drag the focus guides on the picture to place the sharp area."),
        QStringLiteral("Drag the focus guides on the picture to place the sharp area.\n\n"
                       "With Custom Lens the preview draws bokeh edges softer while editing. The export and the 100% "
                       "loupe show full quality.")));
    m_content->layout()->addWidget(section);
    // Opened whenever the lens comes on, from a photo's own settings, a preset
    // or a pasted look as much as from its switch, so a lens in use is never
    // hidden. It is never closed for the user.
    m_refreshers.push_back([this, section, wasOn = false, lastFile = QString()]() mutable {
        const bool on = m_doc.recipe().lens.enabled;
        const QString file = m_doc.filePath();
        if (on && (!wasOn || file != lastFile))
            section->setExpanded(true);
        wasOn = on;
        lastFile = file;
    });
    auto *body = section->body();
    // Sharp area from the focus shape and the depth map, for a picture that
    // has one (DepthSwitch.h): outside the shape the map sets the blur.
    auto depthSetsBlur = [this] {
        const auto &l = m_doc.recipe().lens;
        return l.sharpFrom == 1 && l.usesFocusMask() && !depthMapFile(m_doc.filePath()).isEmpty();
    };
    auto toggleLens = [&](const char *name, bool LensSimulation::*member) {
        auto *row = new ToggleRow(QString::fromUtf8(name));
        body->addWidget(row);
        connect(row, &ToggleRow::toggled, this, [this, member](bool on) {
            edit([&](Recipe &r) { r.lens.*member = on; });
        });
        m_refreshers.push_back([this, row, member] {
            const auto &lens = m_doc.recipe().lens;
            row->setChecked(lens.*member);
            if (member == &LensSimulation::inverted)
                row->setVisible(lens.usesFocusMask());
            if (member == &LensSimulation::guides)
                row->setVisible(lens.usesFocusShape());
        });
    };
    auto profiles = std::make_shared<std::vector<PsfInfo>>();
    auto selected = [this, profiles]() -> const PsfInfo * {
        auto id = QString::fromStdString(m_doc.recipe().lens.profileId);
        for (const auto &p : *profiles) if (p.id == id) return &p;
        return nullptr;
    };
    // A profile opens at the aperture matching the photograph's: its place in
    // the camera lens's range, in stops, mapped onto the profile's range
    // (lensMatchingAperture). Without an f-number in the file, at the lens
    // wide open (the first node of the profile's aperture axis, PsfInfo::apertureMin).
    // Profile aperture runs from the lens's widest aperture to as far as
    // lenses for the format stop down (lensApertureLimit), in third stops.
    auto apertureLimit = [this](const PsfInfo &p) {
        const Recipe &r = m_doc.recipe();
        // the film's own frame: a glass plate's Plate format, so Follow film
        // format stops down as far as choosing that format does
        auto [frameLong, frameShort] = std::pair<double, double>{r.frameLongMM(), r.frameShortMM()};
        if (const ProfilePack *film = m_doc.filmPack(); film && film->isGlassPlate())
            std::tie(frameLong, frameShort) = r.plateFrameMM();
        return lensApertureLimit(p.apertureMin, p.apertureMax,
                                 lensFormatDiagonal(r.lens, p.diagonalMm, frameLong, frameShort));
    };
    auto defaultAperture = [this, apertureLimit](const PsfInfo &p) {
        return lensMatchingAperture(m_doc.photoAperture(), m_doc.photoWidestAperture(), m_doc.photoSmallestAperture(),
                                    p.apertureMin, std::max(apertureLimit(p), p.apertureMin));
    };
    // The focus distance a profile starts at on this photograph: its nearest
    // traced one, further away for a photograph through a longer lens
    // (lensDefaultFocus).
    auto defaultFocus = [this](const PsfInfo &p) {
        const auto &resolved = m_doc.resolvedRecipe();
        return lensDefaultFocus(p.focusMin, p.diagonalMm, p.focalLengthMm, resolved ? resolved->lens.photoFocal35 : 0.0);
    };
    // The scene's own focus distance, in metres, where the depth map gives
    // real distances and sets the blur (the renderer reads it); else 0.
    auto sceneFocus = [this, depthSetsBlur] {
        const auto &resolved = m_doc.resolvedRecipe();
        return depthSetsBlur() && resolved ? resolved->lens.sceneFocusMetres : 0.0;
    };
    auto choice = [&](const char *name, int LensSimulation::*member, const QStringList &names) {
        auto *row = new Choice(QString::fromUtf8(name));
        for (int i = 0; i < names.size(); ++i) row->addItem(names[i], i);
        body->addWidget(row);
        connect(row, &Choice::chosen, this, [this, member](const QVariant &value) {
            edit([&](Recipe &r) {
                r.lens.*member = value.toInt();
                r.lens.preset = 8;
            });
        });
        m_refreshers.push_back([this, row, member, selected] {
            auto &l = m_doc.recipe().lens;
            row->setCurrent(l.*member);
            if (member == &LensSimulation::mode) row->setVisible(l.usesFocusShape());
            if (member == &LensSimulation::shape) {
                row->setVisible(!selected());
                // the Custom Lens's aperture shapes only its blur
                row->setEnabled(l.addBlur);
            }
        });
    };
    toggleLens("Enable lens", &LensSimulation::enabled);
    auto *lensOnly = new ToggleRow(QStringLiteral("Lens only, no film or paper"));
    lensOnly->setHelp(tips::text(QStringLiteral(
        "Shows and exports the picture with the lens alone, without film, paper, grain or print effects. Use it to "
        "export a lens-only TIFF to finish elsewhere."), QStringLiteral(
        "Shows and exports the picture with only the lens applied. Use it to see what the lens alone does, or to export "
        "a lens-only TIFF to finish elsewhere.\n\n"
        "The picture is rendered as Original (\\) shows the file, so a raw file gets the camera's default rendering "
        "and a TIFF or JPEG keeps its own tones.\n\n"
        "- Film, paper, grain, halation, Bloom & Glow, the curves, dodge & burn and graduated exposure are left "
        "out.\n"
        "- The crop and Output's colour space still apply.\n"
        "- Exposure set by hand moves the picture in stops (Auto exposure counts as 0).")));
    body->addWidget(lensOnly);
    connect(lensOnly, &ToggleRow::toggled, this, [this](bool on) { edit([&](Recipe &r) { r.lensOnly = on; }); });
    m_refreshers.push_back([this, lensOnly] { lensOnly->setChecked(m_doc.recipe().lensOnly); });
    auto *scope = new Choice(QStringLiteral("Apply lens to"));
    scope->addItem(QStringLiteral("Entire image"), true);
    scope->addItem(QStringLiteral("Outside the focus area"), false);
    scope->setHelp(tips::text(QStringLiteral(
        "Entire image applies the lens to the whole frame and draws the sharp area as the lens draws focus. Outside "
        "the focus area leaves the sharp area as photographed."), QStringLiteral(
        "**Entire image** keeps the focus mask for where the blur goes, and also gives the sharp area the lens's "
        "in-focus rendering (its sharpness or softness, from the traced point spread) and applies the lens's "
        "characteristics to the whole frame.\n\n"
        "**Outside the focus area** leaves everything inside the focus radius exactly as it was and applies the lens "
        "around it. That covers the blur and, with an optical profile, the lens's characteristics (distortion, "
        "lateral colour, diffraction and its stars, lens bloom, colour cast and vignetting), which fade in over the "
        "fall-off. Distortion bends the surroundings smoothly away from the untouched sharp area.\n\n"
        "The Custom Lens has no in-focus rendering and blurs outside the focus mask either way.")));
    body->addWidget(scope);
    connect(scope, &Choice::chosen, this, [this](const QVariant &value) {
        edit([&](Recipe &r) { r.lens.wholeImage = value.toBool(); });
    });
    // The Custom Lens has no in-focus rendering or other characteristics:
    // it blurs outside the focus mask either way, so the choice is hidden.
    m_refreshers.push_back([this, scope] {
        const auto &l = m_doc.recipe().lens;
        scope->setCurrent(l.wholeImage);
        scope->setVisible(!l.profileId.empty());
    });
    auto *addBlur = new ToggleRow(QStringLiteral("Out-of-focus blur"));
    addBlur->setHelp(tips::text(QStringLiteral(
        "When on, the lens blurs what lies outside the focus area. When off, it adds no blur and applies only its "
        "in-focus rendering and characteristics. The Custom Lens then keeps its glow, softness and vignetting."), QStringLiteral(
        "**When on**, the lens blurs what lies outside the focus area as it would out of focus.\n\n"
        "**When off**, it adds no blur, and the whole frame gets the lens's in-focus rendering and its other "
        "characteristics (diffraction and its stars, distortion, lateral colour, lens bloom, colour cast and "
        "vignetting), as if everything were in focus. This suits a photograph whose own bokeh is already strong "
        "enough.\n\n"
        "With an optical profile this switch is available only with Entire image.\n\n"
        "With the blur off, the Custom Lens keeps what it does in focus:\n"
        "- Spherical aberration softens the sharp picture with a faint halo.\n"
        "- Optical diffusion spreads a glow around it.\n"
        "- Vignetting darkens the corners.\n\n"
        "Its blur settings (Blur strength, Maximum radius, the aperture's shape and the bokeh's look, Highlight "
        "boost) have no effect then and are kept for when the blur is turned on again.")));
    body->addWidget(addBlur);
    connect(addBlur, &ToggleRow::toggled, this, [this](bool on) { edit([&](Recipe &r) { r.lens.addBlur = on; }); });
    m_refreshers.push_back([this, addBlur] {
        const auto &l = m_doc.recipe().lens;
        addBlur->setChecked(l.addBlur);
        addBlur->setVisible(l.wholeImage || l.profileId.empty());
    });
    auto *picker = new Choice(QStringLiteral("Optical profile"));
    picker->setHelp(QStringLiteral(
        "Chooses a lens traced from its patent, or a labelled look model.\n\n"
        "The preview reads a quarter (of 128) or half (of 64 or 96) of the profile's traced rays per channel, so its "
        "bokeh is slightly softer. The export and the 100% loupe read all of them."));
    auto *info = new QLabel;
    info->setWordWrap(true);
    info->setTextFormat(Qt::PlainText);
    auto displayedLegacy = std::make_shared<QString>();
    // The menu is a short list (lenslib::shortList): Custom Lens, the
    // favourites, the lenses chosen last and the base lenses of the current
    // Lens format, each with its format at the right; then Lens Browser…, the
    // lens browser with every lens. A lens not traced yet says so: hovering
    // it shows nothing, as tracing it would hold up the menu.
    static const QString browseValue = QStringLiteral("browse:");
    static const QString followValue = QStringLiteral("film:");
    // what the short list depends on, to list it again only when that changes
    auto menuKey = std::make_shared<QString>();
    auto menuKeyNow = [this, profiles] {
        const Recipe &r = m_doc.recipe();
        return QStringList{lenslib::effectiveFormat(r.lens, filmFormatKey(r)), QString::fromStdString(r.lens.profileId),
                           QString::fromStdString(filmFormatKey(r)), QString::number(lenslib::filmYear(r.filmStock)),
                           QString::number(r.lens.followFilm),
                           favouriteLenses().join(QLatin1Char(',')), recentLenses().join(QLatin1Char(',')),
                           QString::number(showsAllBaseLenses()), QString::number(profiles->size())}
            .join(QLatin1Char('|'));
    };
    auto fillMenu = [this, picker, profiles, menuKey, menuKeyNow] {
        const Recipe &r = m_doc.recipe();
        const QString current = QString::fromStdString(r.lens.profileId);
        const QString format = lenslib::effectiveFormat(r.lens, filmFormatKey(r));
        const QStringList favourites = favouriteLenses(), recent = recentLenses();
        *menuKey = menuKeyNow();
        picker->clear();
        picker->addItem(QStringLiteral("Custom Lens (procedural)"), QString());
        // Lens for this film: the lenses that fit it, the one it picks first
        const QString filmFormat = lenslib::filmLensFormat(filmFormatKey(r));
        const int year = lenslib::filmYear(r.filmStock);
        const std::vector<int> forFilm = lenslib::lensesForFilm(*profiles, filmFormat, year);
        if (!forFilm.empty()) {
            const PsfInfo &pick = (*profiles)[size_t(lenslib::filmPick(*profiles, forFilm, current))];
            if (pick.id != current)
                picker->addItem(QStringLiteral("Lens for this film\t") + pick.name, followValue);
        }
        for (const auto &group : lenslib::shortList(*profiles, favourites, recent, format, showsAllBaseLenses(), current,
                                                    forFilm, lenslib::forFilmHeading(filmFormat, year))) {
            picker->addHeader(group.heading);
            for (int i : group.lenses) {
                const PsfInfo &p = (*profiles)[size_t(i)];
                QStringList right;
                if (const QString label = lenslib::rowLabel(p); !label.isEmpty())
                    right << label;
                if (const QString kind = lenslib::kindLabel(p); !kind.isEmpty())
                    right << kind;
                if (!psf::isReady(p.id))
                    right << QStringLiteral("computed when chosen, 1 to 2 s");
                picker->addItem(right.isEmpty() ? p.name : p.name + QLatin1Char('\t') + right.join(QStringLiteral(" · ")), p.id);
            }
        }
        picker->addHeader(QString());
        picker->addItem(QStringLiteral("Lens Browser… (%1 lenses)").arg(profiles->size()), browseValue);
        bool listed = false;
        for (const auto &p : *profiles) if (p.id == current) listed = true;
        picker->setCurrent(listed ? current : QString());
    };
    auto populate = [this, profiles, displayedLegacy, fillMenu] {
        const QString current = QString::fromStdString(m_doc.recipe().lens.profileId);
        *displayedLegacy = psf::isLegacy(current) ? current : QString();
        *profiles = psf::catalog(*displayedLegacy);
        fillMenu();
    };
    populate();
    // listed afresh as it opens: a lens traced since loses its "computed when chosen"
    picker->combo()->aboutToShow = fillMenu;
    // what choosing a profile does to the edit; hovering it in the menu
    // shows the same on a copy
    auto applyProfile = [profiles,defaultAperture,defaultFocus,apertureLimit](Recipe &r, const QString &id) {
        {
            const PsfInfo *before = nullptr;
            for (const auto &p : *profiles) if (p.id == QString::fromStdString(r.lens.profileId)) before = &p;
            const double beforeLimit = before ? apertureLimit(*before) : 0;
            r.lens.profileId = id.toStdString();
            for (const auto &p : *profiles) if (p.id == id) {
                if (!before) {
                    // From Custom Lens: the photograph's aperture, the profile's own defaults.
                    r.lens.apertureF = defaultAperture(p);
                    r.lens.focusMetres = defaultFocus(p);
                    r.lens.pupilShading = p.defaultPupilShading;
                    r.lens.vignetting = LensSimulation{}.vignetting;
                } else {
                    // From another lens everything stays as set. The aperture
                    // keeps its place in the lens's range, measured in stops:
                    // wide open stays wide open, the smallest aperture stays the
                    // smallest, halfway stays halfway. The focus distance keeps
                    // its place in the lens's focus range the same way (on a
                    // log scale): at close focus stays at close focus, so going
                    // back and forth between lenses returns to where you were.
                    // A distance beyond what the lens was traced at is the
                    // scene's own and stays as set.
                    const double limit = apertureLimit(p);
                    if (before->apertureMin < beforeLimit && p.apertureMin < limit) {
                        const double t = std::clamp(std::log(r.lens.apertureF / before->apertureMin) /
                                                    std::log(beforeLimit / before->apertureMin), 0.0, 1.0);
                        r.lens.apertureF = nearestApertureStop(p.apertureMin * std::pow(limit / p.apertureMin, t),
                                                               p.apertureMin, limit);
                    } else if (p.apertureMin < limit) {
                        r.lens.apertureF = defaultAperture(p);
                    } else {
                        r.lens.apertureF = p.apertureMin; // a fixed aperture
                    }
                    if (r.lens.focusMetres > before->focusMax) {
                        r.lens.focusMetres = std::max(r.lens.focusMetres, p.focusMin);
                    } else if (before->focusMin < before->focusMax && p.focusMin < p.focusMax) {
                        const double t = std::clamp(std::log(r.lens.focusMetres / before->focusMin) /
                                                    std::log(before->focusMax / before->focusMin), 0.0, 1.0);
                        r.lens.focusMetres = p.focusMin * std::pow(p.focusMax / p.focusMin, t);
                    } else {
                        r.lens.focusMetres = p.focusMin;
                    }
                }
                r.lens.enabled = true;
            }
        }
    };
    // the lens a profile opens with from Custom Lens, which its count of
    // changed settings starts from
    m_lensStart = [applyProfile](const Recipe &r) {
        if (r.lens.profileId.empty())
            return LensSimulation{};
        Recipe start;
        start.filmFormat = r.filmFormat;
        start.lens.format = r.lens.format;
        applyProfile(start, QString::fromStdString(r.lens.profileId));
        return start.lens;
    };
    // Whether a lens fits the film (one of lensesForFilm): one that does not
    // says so under the lens, with a link to a lens for this film.
    auto fitsFilm = [this, profiles](const Recipe &r, const QString &id) {
        for (int i : lenslib::lensesForFilm(*profiles, lenslib::filmLensFormat(filmFormatKey(r)),
                                            lenslib::filmYear(r.filmStock)))
            if ((*profiles)[size_t(i)].id == id)
                return true;
        return false;
    };
    auto chooseProfile = [this, applyProfile](QString id) {
        edit([&](Recipe &r) {
            applyProfile(r, id);
            r.lens.followFilm = false;
        });
        noteRecentLens(id);
    };
    // The Lens Browser: a window beside the panel. The picture
    // shows the lens highlighted in it, if traced; its grid renders the
    // picture through each lens with this picture's settings, only the lens
    // changed as choosing it would.
    auto showBrowser = [this, profiles, applyProfile, selected](bool open) {
        if (!m_lensBrowser) {
            if (!open)
                return;
            m_lensBrowser = new LensBrowser(m_doc.appData(), window());
            connect(m_lensBrowser, &LensBrowser::lensHighlighted, this, [this, applyProfile](const QString &id) {
                if (id.isEmpty() || id.toStdString() == m_doc.recipe().lens.profileId || !psf::isReady(id)) {
                    m_doc.endStockPreview();
                    return;
                }
                m_doc.previewEdit([applyProfile, id](Recipe &r) { applyProfile(r, id); });
            });
            connect(m_lensBrowser, &LensBrowser::lensChosen, this, [this, applyProfile](const QString &id) {
                edit([&](Recipe &r) {
                    applyProfile(r, id);
                    r.lens.followFilm = false;
                });
                noteRecentLens(id);
                m_doc.endStockPreview();
            });
            connect(m_lensBrowser, &LensBrowser::favouritesChanged, this, [this] { refresh(); });
            connect(m_lensBrowser, &LensBrowser::closed, this, [this] { m_doc.endStockPreview(); });
            // Ctrl+Z / Ctrl+Y in the browser past its own steps: the picture's
            connect(m_lensBrowser, &LensBrowser::undoEdit, this, [this] { m_doc.history().undo(); });
            connect(m_lensBrowser, &LensBrowser::redoEdit, this, [this] { m_doc.history().redo(); });
        }
        if (!open && !m_lensBrowser->isVisible())
            return;
        const Recipe &r = m_doc.recipe();
        const PsfInfo *p = selected();
        m_lensBrowser->setLenses(*profiles, lenslib::effectiveFormat(r.lens, filmFormatKey(r)), p ? p->diagonalMm : 0,
                                 QString::fromStdString(r.lens.profileId));
        m_lensBrowser->setPicture(m_doc.hasImage() ? m_doc.filePath() : QString(),
                                  [this, applyProfile](const QString &id) -> std::optional<Look> {
                                      if (!m_doc.hasImage())
                                          return std::nullopt;
                                      Look look;
                                      look.recipe = m_doc.recipe();
                                      // the picture as it is, or with Lens off, to compare with
                                      if (id == LensBrowser::noLens)
                                          look.recipe.lens.enabled = false;
                                      else if (id != LensBrowser::asNow)
                                          applyProfile(look.recipe, id);
                                      look.whiteBalance = m_doc.whiteBalance();
                                      look.customTemperature = m_doc.customTemperature();
                                      look.customTint = m_doc.customTint();
                                      return look;
                                  });
        if (!open)
            return;
        m_lensBrowser->showFavourites();
        if (!m_lensBrowser->isVisible()) {
            // beside the panel, on its left
            const QPoint at = mapToGlobal(QPoint(0, 0));
            const QRect screen = this->screen() ? this->screen()->availableGeometry() : QRect();
            int x = at.x() - m_lensBrowser->width() - theme::px(8);
            int y = at.y();
            if (screen.isValid()) {
                // always wholly on the screen
                x = std::clamp(x, screen.left(), std::max(screen.left(), screen.right() - m_lensBrowser->width()));
                y = std::clamp(y, screen.top(), std::max(screen.top(), screen.bottom() - m_lensBrowser->height()));
            }
            m_lensBrowser->move(x, y);
        }
        m_lensBrowser->show();
        m_lensBrowser->raise();
        m_lensBrowser->activateWindow();
        m_lensBrowser->highlight(QString::fromStdString(m_doc.recipe().lens.profileId));
    };
    // A lens for this film (the menu's first item and the link under a lens
    // that does not fit): picks one of lensesForFilm once, when asked. The
    // lens is never changed by itself when the film or its format changes:
    // a lens that no longer fits says so, with this link (Lorenz, 2026-12-10).
    // The scene stays: the focus distance as set (no nearer than the new lens
    // focuses), the f-number where the new lens has it, else the nearest end
    // of its range.
    auto filmLensPick = [this, profiles](const Recipe &r) {
        const std::vector<int> fit =
            lenslib::lensesForFilm(*profiles, lenslib::filmLensFormat(filmFormatKey(r)), lenslib::filmYear(r.filmStock));
        return lenslib::filmPick(*profiles, fit, QString::fromStdString(r.lens.profileId));
    };
    auto useFilmLens = [profiles, applyProfile, apertureLimit, filmLensPick](Recipe &r) {
        const int pick = filmLensPick(r);
        r.lens.followFilm = false;
        if (pick < 0)
            return;
        const QString id = (*profiles)[size_t(pick)].id;
        if (id.toStdString() == r.lens.profileId)
            return;
        const bool hadLens = !r.lens.profileId.empty();
        const double apertureF = r.lens.apertureF;
        const double focusMetres = r.lens.focusMetres;
        applyProfile(r, id);
        if (hadLens) {
            const PsfInfo &p = (*profiles)[size_t(pick)];
            r.lens.focusMetres = std::max(focusMetres, double(p.focusMin));
            const double limit = apertureLimit(p);
            r.lens.apertureF = p.apertureMin < limit ? std::clamp(apertureF, double(p.apertureMin), limit)
                                                     : double(p.apertureMin);
        }
    };
    // the same note for the film's format in Film & Paper, naming the lens
    m_lensMisfit = [this, profiles, fitsFilm, filmLensPick](const Recipe &r) {
        if (!r.lens.enabled || r.lens.profileId.empty())
            return QString();
        const QString id = QString::fromStdString(r.lens.profileId);
        const PsfInfo *p = nullptr;
        for (const auto &l : *profiles)
            if (l.id == id)
                p = &l;
        if (!p || filmLensPick(r) < 0 || fitsFilm(r, id))
            return QString();
        const int year = lenslib::filmYear(r.filmStock);
        if (year > 0 && p->year > year)
            return QStringLiteral("\u26A0 The %1 was made in %2, after this film (%3). It still works as set.")
                .arg(lensShortName(p->name)).arg(p->year).arg(year);
        return QStringLiteral("\u26A0 The %1 was not made for %2, the format of this film. It still works as set.")
            .arg(lensShortName(p->name), lenslib::formatLabel(lenslib::filmLensFormat(filmFormatKey(r))));
    };
    connect(picker, &Choice::chosen, this, [this, picker, chooseProfile, showBrowser, useFilmLens](const QVariant &v) {
        const QString id = v.toString();
        if (id == followValue) {
            edit([&](Recipe &r) {
                useFilmLens(r);
                r.lens.format.clear();   // and on the film's format
            });
            noteRecentLens(QString::fromStdString(m_doc.recipe().lens.profileId));
            return;
        }
        if (id == browseValue) {
            // the button keeps the lens in use
            const QString current = QString::fromStdString(m_doc.recipe().lens.profileId);
            picker->setCurrent(current);
            if (picker->current().toString() != current)
                picker->setCurrent(QString());
            showBrowser(true);
            return;
        }
        chooseProfile(id);
    });
    // hovering a lens in the open menu shows it until the menu closes, as for
    // films and papers (Settings, Preview); a lens not traced yet shows
    // nothing, and leaving the menu shows the lens in use
    connect(picker, &Choice::hovered, this, [this, profiles, applyProfile, filmLensPick, useFilmLens](const QVariant &v) {
        if (!previewsStockOnHover())
            return;
        QString id = v.toString();
        const bool forFilm = id == followValue;
        if (forFilm) {
            // the lens Lens for this film picks
            const int pick = filmLensPick(m_doc.recipe());
            id = pick < 0 ? QString() : (*profiles)[size_t(pick)].id;
        }
        if (!v.isValid() || id.isEmpty() || id == browseValue || id.toStdString() == m_doc.recipe().lens.profileId
            || !psf::isReady(id)) {
            m_doc.endStockPreview();
            return;
        }
        if (forFilm)
            m_doc.previewEdit([useFilmLens](Recipe &r) {
                useFilmLens(r);
                r.lens.format.clear();
            });
        else
            m_doc.previewEdit([applyProfile, id](Recipe &r) { applyProfile(r, id); });
    });
    connect(picker, &Choice::hoverEnded, this, [this] { m_doc.endStockPreview(); });
    auto *importButton = addButton(QStringLiteral("Import lens profile…"));
    connect(importButton,&QPushButton::clicked,this,[this,populate,chooseProfile] {
        const auto path = QFileDialog::getOpenFileName(this,QStringLiteral("Import lens profile"),{},QStringLiteral("FLX PSF atlas (*.flxpsf)"));
        if (path.isEmpty()) return;
        try {
            const QString id = psf::importFile(path);
            populate(); chooseProfile(id);
        } catch (const std::exception &error) {
            QMessageBox::warning(this,QStringLiteral("Lens profile"),QString::fromUtf8(error.what()));
        }
    });
    body->addWidget(picker);
    // a lens that does not fit the film: a yellow line of its own under the
    // lens, then a link to one that does
    auto *misfitNote = new QLabel;
    misfitNote->setWordWrap(true);
    misfitNote->setTextFormat(Qt::PlainText);
    misfitNote->setStyleSheet(QStringLiteral("color: #e3b341;"));
    body->addWidget(misfitNote);
    auto *filmLens = new LinkButton(QString());
    body->addWidget(filmLens);
    body->addWidget(info);
    connect(filmLens, &QPushButton::clicked, this, [this, useFilmLens] { edit([&](Recipe &r) { useFilmLens(r); }); });
    // The traced lenses come as prescriptions and are traced on this
    // computer, once after an install or update, on a worker thread. Until
    // a lens is traced its menu entry has no character data and choosing it
    // waits for the trace.
    auto *tracing = new QLabel;
    tracing->setFont(theme::panelMono(10));
    tracing->setWordWrap(true);
    tracing->setVisible(false);
    auto *tracingBar = new QProgressBar;
    tracingBar->setTextVisible(false);
    tracingBar->setFixedHeight(theme::px(4));
    tracingBar->setVisible(false);
    body->addWidget(tracing);
    body->addWidget(tracingBar);
    QPointer<Inspector> self(this);
    psf::prepareBuiltins([self, tracing, tracingBar, populate](int done, int total, const QString &name) {
        QMetaObject::invokeMethod(qApp, [self, tracing, tracingBar, populate, done, total, name] {
            if (!self) return;
            // a finished lens gets its full menu entry
            if (done > 0) {
                populate();
                self->refresh();
            }
            tracing->setVisible(done < total);
            tracingBar->setVisible(done < total);
            if (done >= total) return;
            tracing->setText(QStringLiteral("Tracing base lens %1 of %2 from its prescription (%3). This happens once "
                                            "after an install or update. Other lenses are traced when first chosen.").arg(done + 1).arg(total).arg(name));
            tracingBar->setRange(0, total);
            tracingBar->setValue(done);
        }, Qt::QueuedConnection);
    });
    // The lens's sharpness in focus, from its traced spot (lensNote): one
    // line to read at a glance, its verdict and MTF50 in line pairs per
    // picture height, and under it, smaller, how it was found and what the
    // photograph's sensor makes of it.
    auto *sharpness = new QWidget;
    auto *sharpnessLayout = new QVBoxLayout(sharpness);
    sharpnessLayout->setContentsMargins(0, theme::px(2), 0, theme::px(2));
    sharpnessLayout->setSpacing(theme::px(1));
    auto *sharpnessTop = new QHBoxLayout;
    sharpnessTop->setContentsMargins(0, 0, 0, 0);
    sharpnessTop->setSpacing(theme::px(4));
    auto *sharpnessVerdict = new QLabel;
    sharpnessVerdict->setFont(theme::panelLabel());
    auto *sharpnessValue = new QLabel;
    sharpnessValue->setFont(theme::panelMono(11));
    sharpnessVerdict->setWordWrap(true);
    sharpnessTop->addWidget(sharpnessVerdict, 1);
    sharpnessTop->addWidget(sharpnessValue);
    sharpnessLayout->addLayout(sharpnessTop);
    auto *sharpnessDetail = new QLabel;
    sharpnessDetail->setFont(theme::panelSmall());
    sharpnessDetail->setWordWrap(true);
    sharpnessDetail->setTextFormat(Qt::PlainText);
    sharpnessDetail->setStyleSheet(QStringLiteral("color: %1;").arg(theme::secondary().name()));
    sharpnessLayout->addWidget(sharpnessDetail);
    sharpness->setToolTip(tips::text(QStringLiteral(
        "The estimated sharpness in focus, as MTF50 in line pairs per picture height averaged over the picture. Higher "
        "values are sharper, from soft below 500 to very sharp above 1,500."), QStringLiteral(
        "This is an estimate of how sharply the lens draws what is in focus, at the current aperture and soft-focus "
        "position. It is computed from the traced in-focus spots.\n\n"
        "A lens is sharpest at the centre and softer toward the corners, so the verdict uses the average over the "
        "whole picture. The line under it gives the values at the centre, halfway to the corners and in the "
        "corners.\n\n"
        "MTF50 is the finest pattern of lines the lens still renders at half its contrast. The unit lp/ph means line "
        "pairs per picture height, which is the number of such line pairs that fit along the short side of the "
        "picture, so it compares lenses across formats. The unit lp/mm counts the same line pairs on the film itself. "
        "Higher values are sharper.\n\n"
        "- Below 500 lp/ph a lens is soft.\n"
        "- From 500 to 1,000 it is moderately sharp.\n"
        "- From 1,000 to 1,500 it is sharp.\n"
        "- Above 1,500 it is very sharp.\n\n"
        "A sensor records at most half its pixel height in lp/ph. The value of the lens and the pixels together is an "
        "upper limit, because the lens that took the photograph, Bayer demosaicing and an anti-aliasing filter lower "
        "it further. Film grain is not counted.")));
    body->addWidget(sharpness);
    m_refreshers.push_back([this, sharpness, sharpnessVerdict, sharpnessValue, sharpnessDetail, selected] {
        const auto *p = selected();
        // lensNote(nullptr) gives the verdict, the value and the detail, separated by tabs
        const QStringList parts = (p ? lensNote(nullptr, *p) : QString()).split(QLatin1Char('\t'));
        sharpness->setVisible(parts.size() == 3);
        if (parts.size() != 3) return;
        sharpnessVerdict->setText(parts[0]);
        sharpnessValue->setText(parts[1]);
        sharpnessDetail->setText(parts[2]);
        sharpnessDetail->setVisible(!parts[2].isEmpty());
    });
    // A control only this lens has, such as the Varisoft's soft-focus ring,
    // sits right under its description, marked with the accent, so it is
    // seen when switching lenses.
    auto *ownBox = new QFrame;
    ownBox->setObjectName(QStringLiteral("lensOwnControls"));
    ownBox->setStyleSheet(QStringLiteral("#lensOwnControls { border-left: %1px solid %2; }")
                              .arg(theme::px(2)).arg(theme::accent().name()));
    auto *ownLayout = new QVBoxLayout(ownBox);
    ownLayout->setContentsMargins(theme::px(8), theme::px(2), 0, theme::px(2));
    ownLayout->setSpacing(theme::px(2));
    auto *ownCaption = new QLabel(QStringLiteral("Only on this lens"));
    ownCaption->setFont(theme::panelMono(10));
    ownCaption->setStyleSheet(QStringLiteral("color: %1;").arg(theme::accent().name()));
    ownLayout->addWidget(ownCaption);
    body->addWidget(ownBox);
    m_refreshers.push_back([ownBox, selected] {
        const auto *p = selected();
        ownBox->setVisible(p && p->softFocusRing);
    });
    body->addWidget(importButton);
    m_listLenses = populate;
    // "Made for 6x6. Simulated on 35 mm: ...", and a way to the lens's own format
    auto *ownFormat = new LinkButton(QString());
    body->addWidget(ownFormat);
    connect(ownFormat, &QPushButton::clicked, this, [this, selected] {
        const PsfInfo *p = selected();
        if (!p || lenslib::ownFormat(*p).isEmpty())
            return;
        const std::string own = lenslib::ownFormat(*p).toStdString();
        edit([&](Recipe &r) { r.lens.format = own; });
    });
    m_refreshers.push_back([this, picker, info, ownFormat, selected, displayedLegacy, populate, fillMenu, menuKey, menuKeyNow,
                            showBrowser, profiles, fitsFilm, filmLensPick, filmLens, misfitNote] {
        auto id = QString::fromStdString(m_doc.recipe().lens.profileId);
        const Recipe &r = m_doc.recipe();
        const QString format = lenslib::effectiveFormat(r.lens, filmFormatKey(r));
        if (*displayedLegacy != (psf::isLegacy(id) ? id : QString())) populate();
        else if (*menuKey != menuKeyNow())
            fillMenu();
        showBrowser(false);
        const auto *p = selected();
        picker->setCurrent(p ? id : QString());
        const QString own = p ? lenslib::ownFormat(*p) : QString();
        // On a glass plate the plate is the frame: a lens of another size is
        // flagged in yellow with a lens for the plate instead, so no link
        // offers to simulate the plate at the lens's size.
        bool plate = false;
        try {
            plate = m_doc.packs().pack(r.filmStock).isGlassPlate();
        } catch (const std::exception &) {
        }
        ownFormat->setVisible(p && !own.isEmpty() && !p->madeFor.contains(format) && !plate);
        ownFormat->setText(QStringLiteral("Use this lens's own format (%1)").arg(lenslib::formatLabel(own)));
        static const QHash<QString, QString> origin = {
            {"measured", "Measured physical lens profile"}, {"patent-simulation", "Patent-derived optical design"},
            {"published-prescription", "Prescription published in a book"},
            {"historical-reconstruction", "Reconstruction without a surviving prescription"},
            {"generic-design", "Generic optical design family"}, {"artistic", "Artistically inspired approximation"}
        };
        const QString formatLine = p ? lenslib::formatLine(*p, format, p->diagonalMm) : QString();
        // a lens that does not fit the film says so in yellow; it is never
        // changed by itself, and it still renders as it always does
        const int pick = p ? filmLensPick(r) : -1;
        const bool misfit = p && pick >= 0 && !fitsFilm(r, id);
        if (misfit) {
            const int year = lenslib::filmYear(r.filmStock);
            const bool newer = year > 0 && p->year > year;
            misfitNote->setText(
                newer ? QStringLiteral("\u26A0 This lens was made in %1, after this film (%2). It still works as set.")
                            .arg(p->year).arg(year)
                      : QStringLiteral("\u26A0 This lens was not made for %1, the format of this film. It still works "
                                       "as set.")
                            .arg(lenslib::formatLabel(lenslib::filmLensFormat(filmFormatKey(r)))));
            filmLens->setText(QStringLiteral("Use a lens for this film: %1").arg((*profiles)[size_t(pick)].name));
        }
        misfitNote->setVisible(misfit);
        filmLens->setVisible(misfit);
        // format, description and source as paragraphs of their own
        info->setText(p ? (formatLine.isEmpty() ? QString() : formatLine + "\n\n") +
                          (p->description.isEmpty() ? QString() : p->description + "\n\n") +
                          origin.value(p->category) + " · " + p->attribution : id.isEmpty() ?
                      QStringLiteral("Artistically inspired procedural approximation") :
                      QStringLiteral("This profile is unavailable, so the Custom Lens is used. Import the original "
                          "profile to restore it."));
        info->setToolTip(p ? p->source.toHtmlEscaped() + "<br>" + p->license.toHtmlEscaped() +
                             "<br>" + p->assumptions.toHtmlEscaped() : QString());
    });
    // The controls in the order a photographer sets up a real lens: the
    // format and aperture first, with the aperture's rotation and aspect
    // ratio and the diffraction stars its blades draw right under it; then where the picture stays sharp (the
    // focus distance with it, above the depth map's own sliders: the distance
    // is set first, and Depth range only adjusts what it gives); then the
    // lens's character, from what changes the picture most to what changes
    // it least; then the blur's own limits, Highlight boost and the Custom
    // Lens's aperture. A control missing from this list keeps the order of
    // lensControls, at the end.
    using LS = LensSimulation;
    static constexpr double LensSimulation::*panelOrder[] = {
        &LS::apertureF, &LS::rotation, &LS::squeeze, &LS::starGain, &LS::starThreshold,
        &LS::size, &LS::falloff, &LS::signedDefocus, &LS::focusMetres, &LS::depthField, &LS::depthRange,
        &LS::aspect, &LS::angle, &LS::falloffAspect, &LS::falloffAngle,
        &LS::lensAmount, &LS::bokehGain, &LS::focusGain, &LS::offAxisGain, &LS::vignetting, &LS::pupilShading,
        &LS::distortionGain, &LS::chromaticGain, &LS::glareGain, &LS::diffractionGain, &LS::castGain, &LS::softFocus,
        &LS::amount, &LS::radius,
        &LS::highlightBoost, &LS::highlightThreshold, &LS::boost, &LS::threshold, &LS::knee, &LS::saturation,
        &LS::blades, &LS::curve, &LS::edge, &LS::center, &LS::soft, &LS::cat,
        &LS::swirl, &LS::field, &LS::aberration, &LS::diffusion, &LS::customVignetting,
    };
    std::vector<const LensControl *> ordered;
    for (double LensSimulation::*member : panelOrder)
        for (const LensControl &p : lensControls)
            if (p.member == member) ordered.push_back(&p);
    for (const LensControl &p : lensControls)
        if (std::find(std::begin(panelOrder), std::end(panelOrder), p.member) == std::end(panelOrder))
            ordered.push_back(&p);
    for (const LensControl *control : ordered) {
        const LensControl &p = *control;
        if (p.member == &LensSimulation::size) {
            auto *heading = new QLabel(QStringLiteral("Sharp area"));
            heading->setFont(theme::panelLabel());
            heading->setToolTip(QStringLiteral("These controls set where the picture stays sharp and how the blur "
                                               "grows around it. They cover the focus shape drawn on the picture and, "
                                               "with a depth map, the scene's depth as well."));
            body->addWidget(heading);
            m_refreshers.push_back([this, heading] { heading->setVisible(m_doc.recipe().lens.usesFocusMask()); });
            // Off: no focus shape, only the focus masks decide what blurs
            auto *shapeOn = new ToggleRow(QStringLiteral("Focus shape"));
            shapeOn->setHelp(tips::text(QStringLiteral(
                "When off, there is no focus shape. The whole picture stays sharp and only the focus masks blur it. "
                "With Invert focus mask on, the whole picture blurs and the masks keep parts sharp."), QStringLiteral(
                "**When on**, the ellipse or band drawn on the picture keeps its inside sharp and the blur grows over "
                "Focus fall-off.\n\n"
                "**When off**, there is no focus shape. The whole picture stays sharp, and only the focus masks below "
                "decide what blurs.\n"
                "- A mask at +100% then blurs as much as Background / foreground and the lens settings blur the "
                "scene.\n"
                "- With Invert focus mask on, the whole picture blurs instead and masks on the deblur side keep parts "
                "sharp.\n"
                "- Respect focus area and Adaptive blur / deblur need a focus shape and do nothing while it is "
                "off.\n\n"
                "The shape's size, place and fall-off are kept for when it is turned on again.")));
            body->addWidget(shapeOn);
            connect(shapeOn, &ToggleRow::toggled, this, [this](bool on) {
                edit([&](Recipe &r) { r.lens.focusShapeOn = on; });
            });
            m_refreshers.push_back([this, shapeOn] {
                const auto &l = m_doc.recipe().lens;
                shapeOn->setVisible(l.usesFocusMask());
                shapeOn->setChecked(l.focusShapeOn);
            });
            // the shape is chosen first, then sized and placed
            choice("Focus mask shape", &LensSimulation::mode, {"Elliptical", "Linear"});
            // the focus shape's lines and points on the picture, with the shape's own settings
            toggleLens("Show radial mask guides", &LensSimulation::guides);
            // What sets the sharp area, offered for a picture that has a depth map or can be given one.
            auto *from = new Choice(QStringLiteral("Sharp area from"));
            from->addItem(QStringLiteral("Focus shape"), 0);
            from->addItem(QStringLiteral("Focus shape and depth map (experimental)"), 1);
            from->setHelp(QStringLiteral(
                "Chooses what decides which parts of the picture stay sharp.\n\n"
                "With **Focus shape**, the ellipse or band drawn on the picture stays sharp, sized by Focus radius "
                "and Focus fall-off, and everything outside it blurs by the same amount, set by Background / "
                "foreground.\n\n"
                "With **Focus shape and depth map** (experimental), the picture stays sharp inside the focus shape as "
                "before, and outside it the picture's depth map sets the blur. What lies at the distance of the focus "
                "point (the shape's centre dot) stays sharp there too, and everything else blurs by how far in front "
                "of or behind that distance it lies.\n"
                "- Over Focus fall-off the blur grows from none to what the depth gives.\n"
                "- A small Focus radius leaves the blur to the depth alone, while a shape drawn around the subject "
                "keeps all of it sharp where the depth map is wrong.\n"
                "- How large the blur is at a distance follows the lens, so a wider Profile aperture, a larger Lens "
                "format and a closer focus distance blur more.\n"
                "- With a depth map that gives distances in metres the focus distance is the scene's own, and Profile "
                "focus distance is not shown.\n\n"
                "The map is made the first time a picture asks for it, by a depth model on the graphics card in a few "
                "seconds, and is then kept. A picture taken through a long lens (from 200 mm in 35 mm terms) gets a "
                "map without metres, because the model misjudges those distances.\n\n"
                "This option is experimental because the map is the model's estimate from this one picture. It is "
                "often inaccurate at outlines and at thin or fine structures (twigs, hair, fences, glass), where the "
                "blur can then show hard or stepped edges and bands, and the picture renders more slowly. The focus "
                "shape alone is the dependable way."));
            body->addWidget(from);
            // Said in the panel too while the depth map sets the blur: the
            // choice's own text is cut short at the panel's width.
            auto *trialNote = ::note(QStringLiteral(
                "This option is experimental. The depth is a model's estimate from this one picture, so outlines, thin "
                "structures and fine detail are often placed at the wrong depth. That shows as hard or stepped edges "
                "in the blur, and the picture renders more slowly. Show focus map shows what the map makes of the "
                "picture."));
            body->addWidget(trialNote);
            connect(from, &Choice::chosen, this, [this](const QVariant &v) {
                edit([&](Recipe &r) {
                    r.lens.sharpFrom = v.toInt();
                    r.lens.preset = 8;
                });
            });
            // Without the depth model there is no depth map to choose: its
            // download is offered here, where the choice would be.
            auto *modelNote = ::note(QString());
            body->addWidget(modelNote);
            auto *modelGet = new LinkButton(QStringLiteral("Download the depth model (1.3 GB)"));
            body->addWidget(modelGet);
            auto *modelStop = new LinkButton(QStringLiteral("Stop the download"));
            body->addWidget(modelStop);
            connect(modelGet, &QPushButton::clicked, this, [] { ModelDownload::model().start(); });
            connect(modelStop, &QPushButton::clicked, this, [] { ModelDownload::model().cancel(); });
            connect(&ModelDownload::model(), &ModelDownload::changed, this, &Inspector::refresh);
            m_refreshers.push_back([this, modelNote, modelGet, modelStop] {
                const auto &l = m_doc.recipe().lens;
                const ModelDownload &download = ModelDownload::model();
                // no flx-depth beside the app: a build without it, which cannot use the model either
                const bool missing = QFileInfo(depthRunnerFile()).isFile() && !QFileInfo(depthModelFile()).isFile();
                const bool shown = depthBlurOn() && l.usesFocusMask() && m_doc.hasImage() && missing
                                   && depthMapFile(m_doc.filePath()).isEmpty();
                QString text;
                if (download.active())
                    text = download.fraction() >= 0
                        ? QStringLiteral("Downloading the depth model, %1% of %2 GB. An interrupted download resumes "
                            "where it stopped.")
                              .arg(qRound(download.fraction() * 100))
                              .arg(double(download.totalBytes()) / (1024.0 * 1024 * 1024), 0, 'f', 2)
                        : QStringLiteral("Downloading the depth model.");
                else
                    text = (download.error().isEmpty() ? QString() : capitalised(download.error()) + QStringLiteral(". "))
                           + QStringLiteral("This option is experimental. With the depth model the blur can "
                                            "follow the scene's depth. What lies "
                                            "at the focus point's distance stays sharp and the rest blurs by how far "
                                            "in front of or behind it lies. The model (MoGe-2, 1.3 GB) is downloaded "
                                            "once from its authors' repository on huggingface.co and runs on this "
                                            "computer's graphics card, so no picture leaves the computer.");
                modelNote->setText(text);
                modelNote->setVisible(shown);
                modelGet->setVisible(shown && !download.active());
                modelStop->setVisible(shown && download.active());
            });
            // The depth map is made the first time a picture's lens asks for
            // it (Document::makeDepthMap), which takes some seconds: what
            // goes on meanwhile, and what went wrong if it did.
            auto *depthNote = ::note(QString());
            body->addWidget(depthNote);
            auto *depthAgain = new LinkButton(QStringLiteral("Try the depth map again"));
            body->addWidget(depthAgain);
            connect(depthAgain, &QPushButton::clicked, this, [this] { m_doc.makeDepthMap(); });
            m_refreshers.push_back([this, from, trialNote, depthNote, depthAgain] {
                const auto &l = m_doc.recipe().lens;
                const bool has = !depthMapFile(m_doc.filePath()).isEmpty();
                const bool offered = l.usesFocusMask() && m_doc.hasImage() && (has || depthMapsCanBeMade());
                from->setVisible(offered);
                from->setCurrent(l.sharpFrom);
                const bool wanted = offered && l.sharpFrom == 1;
                trialNote->setVisible(wanted);
                const bool asked = wanted && !has;
                // a map the app made itself can be made again, after a newer
                // build or model; one from FLX_DEPTH_DIR is not the app's
                const bool own = wanted && has && depthMapsCanBeMade()
                                 && QFileInfo(depthMapFile(m_doc.filePath())) == QFileInfo(madeDepthMapFile(m_doc.filePath()));
                const bool making = m_doc.depthMapBeingMade();
                const QString error = m_doc.depthMapError();
                QString text;
                if (asked && making)
                    text = QStringLiteral("Making this picture's depth map. This happens once, and the map is kept for "
                        "the next time. Until it is ready, the focus shape alone sets the blur.");
                else if (own && making)
                    text = QStringLiteral("Making this picture's depth map again. Until it is ready, the present map "
                        "sets the blur.");
                else if (asked && !error.isEmpty())
                    text = QStringLiteral("No depth map was made because %1. The focus shape alone sets the blur.").arg(error);
                else if (own && !error.isEmpty())
                    text = QStringLiteral("The depth map was not made again because %1. The present map sets the blur.").arg(error);
                depthNote->setText(text);
                depthNote->setVisible(!text.isEmpty());
                depthAgain->setText(own ? QStringLiteral("Make the depth map again") : QStringLiteral("Try the depth map again"));
                depthAgain->setVisible(!making && (own || (asked && !error.isEmpty())));
            });
        }
        if (p.member == &LensSimulation::blades)
            choice("Aperture shape", &LensSimulation::shape, {"Round", "Polygonal"});
        if (p.member == &LensSimulation::cx || p.member == &LensSimulation::cy) continue;
        if (p.member == &LensSimulation::apertureF) {
            auto *format = new Choice(QStringLiteral("Lens format"));
            format->addItem(QStringLiteral("Follow film format"), QString());
            for (const LensFormat &f : lensFormats)
                format->addItem(QString::fromUtf8(f.name), QString::fromUtf8(f.key));
            format->addItem(QStringLiteral("Profile's own design format"), QStringLiteral("native"));
            format->setHelp(tips::text(QStringLiteral(
                "Sets the frame size the lens is used on. It follows the film format by default, and a larger format "
                "blurs more at the same f-number."), QStringLiteral(
                "Sets the frame the lens is used on. By default it follows the film format under Film & Paper.\n\n"
                "The lens is scaled with the format so the picture keeps its framing, as an equivalent lens would. At "
                "the same f-number and focus distance a larger format blurs more.")));
            body->addWidget(format);
            connect(format, &Choice::chosen, this, [this](const QVariant &v) {
                edit([&](Recipe &r) { r.lens.format = v.toString().toStdString(); });
            });
            // As with the film's reference paper: a link back to following
            // the film format, shown only while another format is chosen,
            // not one the same size as the film's (35 mm on 35 mm film, 4x5
            // on a 4x5 plate), which already gives what following gives.
            auto *followFilm = new LinkButton(QStringLiteral("Follow the film format"));
            body->addWidget(followFilm);
            connect(followFilm, &QPushButton::clicked, this, [this] {
                edit([&](Recipe &r) { r.lens.format.clear(); });
            });
            m_refreshers.push_back([this, format, followFilm, selected] {
                const Recipe &r = m_doc.recipe();
                const auto &l = r.lens;
                format->setVisible(selected() != nullptr);
                format->setCurrent(QString::fromStdString(l.format));
                bool sameAsFilm = false;
                if (const LensFormat *chosen = lensFormat(l.format)) {
                    const std::string key = filmFormatKey(r);
                    std::pair<double, double> frame{r.frameLongMM(), r.frameShortMM()};
                    for (const PlateFormat &plate : plateFormats)
                        if (key == plate.key)
                            frame = {plate.longMM, plate.shortMM};
                    sameAsFilm = lenslib::filmLensFormat(key) == QString::fromLatin1(chosen->key)
                                 && chosen->longMM == frame.first && chosen->shortMM == frame.second;
                }
                followFilm->setVisible(selected() != nullptr && !l.format.empty() && !sameAsFilm);
            });
        }
        if (p.member == &LensSimulation::amount) {
            auto *advanced = new ToggleRow(QStringLiteral("Advanced blur controls"));
            advanced->setHelp(QStringLiteral(
                "With an optical profile the blur follows the lens, aperture and format physically. Turn this on "
                "to scale it with Blur strength and limit it with Maximum radius."));
            body->addWidget(advanced);
            connect(advanced, &ToggleRow::toggled, this, [this](bool on) {
                edit([&](Recipe &r) {
                    // Start exactly where the physical blur was, so the picture
                    // does not change: full strength, the physical limit.
                    // Only the first time: after that it brings back what you had.
                    if (on && !r.lens.advancedBlur && !r.lens.advancedBlurSet) {
                        r.lens.amount = 100;
                        r.lens.radius = LensSimulation::simpleRadiusCap;
                    }
                    if (on) r.lens.advancedBlurSet = true;
                    r.lens.advancedBlur = on;
                });
            });
            m_refreshers.push_back([this, advanced, selected] {
                advanced->setVisible(selected() != nullptr);
                advanced->setChecked(m_doc.recipe().lens.advancedBlur);
            });
        }
        if (p.member == &LensSimulation::highlightBoost) {
            auto *follows = new ToggleRow(QStringLiteral("Highlight boost follows film and paper"));
            follows->setHelp(tips::text(QStringLiteral(
                "Scales the boost to the contrast of the film, paper and Contrast, so bokeh highlights stand out "
                "approximately equally on every stock."), QStringLiteral(
                "**When on**, the boost is scaled by how contrasty the film, paper and Contrast print compared with "
                "Portra 400 on Endura, so bokeh highlights stand out approximately equally on every stock.\n\n"
                "**When off**, the boost is a fixed lift in scene light.")));
            body->addWidget(follows);
            // what following the print does to this picture, shown while it is on
            auto *followsValue = new QLabel;
            followsValue->setFont(theme::panelMono(10));
            body->addWidget(followsValue);
            connect(follows, &ToggleRow::toggled, this, [this](bool on) {
                edit([&](Recipe &r) { r.lens.highlightFollowsPrint = on; });
            });
            m_refreshers.push_back([this, follows, followsValue] {
                const LensSimulation &l = m_doc.recipe().lens;
                follows->setVisible(!l.advancedHighlights);
                follows->setChecked(l.highlightFollowsPrint);
                // the Custom Lens's highlight boost lives in its blur
                follows->setEnabled(!l.profileId.empty() || l.addBlur);
                const auto &resolved = m_doc.resolvedRecipe();
                const double ratio = resolved ? resolved->lens.printContrastRatio : 0;
                followsValue->setVisible(!l.advancedHighlights && l.highlightFollowsPrint && ratio > 0);
                if (ratio > 0)
                    followsValue->setText(QStringLiteral("%1\u00d7 contrast, %2 EV")
                                              .arg(ratio, 0, 'f', 2)
                                              .arg(-std::log2(ratio), 0, 'f', 2));
            });
            auto *advanced = new ToggleRow(QStringLiteral("Advanced highlight controls"));
            advanced->setHelp(QStringLiteral("Sets the highlight boost in EV and shows its threshold, knee and "
                                             "saturation to adjust by hand."));
            body->addWidget(advanced);
            connect(advanced, &ToggleRow::toggled, this, [this](bool on) {
                edit([&](Recipe &r) {
                    // The first time, start the advanced controls at exactly what the simple
                    // boost does to this picture, so the picture does not
                    // change. Leaving advanced mode returns to the simple
                    // percentage as it was.
                    if (on && !r.lens.advancedHighlights && !r.lens.advancedHighlightsSet) {
                        LensSimulation simple = r.lens;
                        if (const auto &resolved = m_doc.resolvedRecipe()) {
                            simple.scene = resolved->lens.scene;
                            simple.printContrastRatio = resolved->lens.printContrastRatio;
                        }
                        r.lens.boost = std::clamp(simple.boostEV(), 0.0, 4.0);
                        r.lens.threshold = std::clamp(simple.thresholdEV(), -6.0, 6.0);
                        r.lens.knee = simple.kneeEV();
                        r.lens.saturation = simple.boostSaturation();
                    }
                    if (on) r.lens.advancedHighlightsSet = true;
                    r.lens.advancedHighlights = on;
                });
            });
            m_refreshers.push_back([this, advanced] {
                const LensSimulation &l = m_doc.recipe().lens;
                advanced->setChecked(l.advancedHighlights);
                advanced->setEnabled(!l.profileId.empty() || l.addBlur);
            });
        }
        if (p.member == &LensSimulation::lensAmount) {
            auto *heading = new QLabel(QStringLiteral("Lens character"));
            heading->setFont(theme::panelLabel());
            heading->setToolTip(QStringLiteral("These sliders set what the chosen lens does to the light besides its "
                                               "focus, each as a share of the traced lens. They are applied before "
                                               "the light reaches the film.\n\n"
                                               "- 100% is the real lens.\n"
                                               "- 0% turns the effect off.\n"
                                               "- 200% doubles it."));
            body->addWidget(heading);
            m_refreshers.push_back([selected, heading] { heading->setVisible(selected() != nullptr); });
        }
        if (p.member == &LensSimulation::starGain) {
            // Stars are off until turned on here; their Strength and
            // Threshold show below while they are on.
            auto *stars = new ToggleRow(QStringLiteral("Diffraction stars"));
            stars->setHelp(tips::text(QStringLiteral(
                "Draws the spikes that the iris blades diffract around bright lamps. They are off by default, and "
                "turning them on shows their Strength and Threshold."), QStringLiteral(
                "Draws the spikes that the iris blades diffract around bright lamps, using the light the raw file "
                "clipped.\n\n"
                "They are off by default because they add light around every lamp in focus, which a soft lens or a "
                "strong Highlight boost can make too bright. Turn them on to set their Strength and Threshold.")));
            body->addWidget(stars);
            connect(stars, &ToggleRow::toggled, this, [this](bool on) {
                edit([&](Recipe &r) { r.lens.stars = on; r.lens.preset = 8; });
            });
            m_refreshers.push_back([this, stars, selected] {
                const auto *profile = selected();
                stars->setVisible(profile && profile->character.hasPupil && profile->character.blades >= 3);
                stars->setChecked(m_doc.recipe().lens.stars);
            });
        }
        if (p.member == &LensSimulation::falloffAspect) {
            // right under Focus fall-off
            auto *lock = new ToggleRow(QStringLiteral("Lock fall-off to focus shape"));
            lock->setHelp(tips::text(QStringLiteral(
                "When locked, the fall-off has the focus shape's shape and rotation. When unlocked, it gets its own, "
                "for example an oval fall-off around a round sharp area."), QStringLiteral(
                "With the padlock **closed** (locked), the fall-off's outer boundary is the focus shape grown by Focus "
                "fall-off, with the same shape, aspect ratio and rotation.\n\n"
                "With the padlock **open**, the boundary gets its own shape, aspect ratio and rotation, for example "
                "an oval fall-off around a round sharp area, so the blur arrives sooner above and below than at the "
                "sides. Its size still follows Focus fall-off.\n\n"
                "Unlocking starts from the current shape, so the picture does not change. On the picture the unlocked "
                "outline is dashed.")));
            lock->setLockIcon(true);
            body->addWidget(lock);
            connect(lock, &ToggleRow::toggled, this, [this](bool on) {
                edit([&](Recipe &r) {
                    if (!on && r.lens.falloffLocked) {
                        r.lens.falloffMode = r.lens.mode;
                        r.lens.falloffAspect = r.lens.aspect;
                        r.lens.falloffAngle = r.lens.angle;
                    }
                    r.lens.falloffLocked = on;
                    r.lens.preset = 8;
                });
            });
            auto *outerShape = new Choice(QStringLiteral("Fall-off shape"));
            outerShape->addItem(QStringLiteral("Elliptical"), 0);
            outerShape->addItem(QStringLiteral("Linear"), 1);
            outerShape->setHelp(tips::text(QStringLiteral(
                "Sets the shape of the unlocked fall-off to an ellipse or to a band between two parallel lines."), QStringLiteral(
                "Sets the outer boundary's own shape while the fall-off is unlocked.\n\n"
                "**Elliptical** is an ellipse around the focus area.\n\n"
                "**Linear** is a band whose blur is full beyond two parallel lines. A linear fall-off around a round "
                "focus area blurs only above and below it, and the sides stay sharper.")));
            body->addWidget(outerShape);
            connect(outerShape, &Choice::chosen, this, [this](const QVariant &v) {
                edit([&](Recipe &r) {
                    r.lens.falloffMode = v.toInt();
                    r.lens.preset = 8;
                });
            });
            m_refreshers.push_back([this, lock, outerShape] {
                const auto &l = m_doc.recipe().lens;
                lock->setVisible(l.usesFocusShape());
                lock->setChecked(l.falloffLocked);
                outerShape->setVisible(l.usesFocusShape() && !l.falloffLocked);
                outerShape->setCurrent(l.falloffMode);
            });
        }
        auto *row = new ParamSlider(QString::fromUtf8(p.title), p.low, p.high, LensSimulation{}.*p.member,
                                    p.decimals, QString::fromUtf8(p.unit));
        row->setHelp(lensTooltip(p.key, QString::fromUtf8(p.help)));
        // the stars' strength and threshold belong to Diffraction stars above
        // them, the boost's threshold to Highlight boost
        if (p.member == &LensSimulation::starGain || p.member == &LensSimulation::starThreshold ||
            p.member == &LensSimulation::highlightThreshold)
            row->setSubItem(true);
        // Alt while dragging the boost's threshold (or the advanced one, or
        // its knee) shows the highlights it selects
        if (p.member == &LensSimulation::highlightThreshold || p.member == &LensSimulation::threshold ||
            p.member == &LensSimulation::knee)
            connect(row, &ParamSlider::altDragChanged, this, [this](bool on) { m_doc.setEffectMask(on ? 3 : 0, false); });
        // the unlocked fall-off's own aspect and rotation belong to it
        if (p.member == &LensSimulation::falloffAspect || p.member == &LensSimulation::falloffAngle) row->setSubItem(true);
        // Focus fall-off and Background / foreground shape the blur around
        // Focus radius, so they sit under it.
        if (p.member == &LensSimulation::falloff || p.member == &LensSimulation::signedDefocus) row->setSubItem(true);
        // the depth map's own sliders sit there too, while a map sets the blur
        if (p.member == &LensSimulation::depthField || p.member == &LensSimulation::depthRange) row->setSubItem(true);
        if (p.member == &LensSimulation::depthRange) row->setLogarithmic(true);
        // every stop as wide as the next
        if (p.member == &LensSimulation::apertureF) row->setLogarithmic(true);
        // from close focus to the far distance, each doubling as wide as the next
        if (p.member == &LensSimulation::focusMetres) row->setLogarithmic(true);
        // Large radii reach past the corners; the track keeps small ones precise.
        if (p.member == &LensSimulation::size || p.member == &LensSimulation::falloff) row->setLogarithmic(true);
        // The blur radius grows linearly with Blur strength, but the track
        // gives most of its length to small values so subtle bokeh is easy
        // to set: 1% sits at 16% of the track, 18% at the middle.
        if (p.member == &LensSimulation::amount) row->setExponent(2.5);
        // Diffraction progressive: fine steps near 0%, where it starts to soften
        if (p.member == &LensSimulation::diffractionGain) row->setExponent(2);
        QVBoxLayout *target = p.member == &LensSimulation::softFocus ? ownLayout : body;
        target->addWidget(row);
        // What the slider does to this lens at the current settings, in
        // physical terms, so a characteristic this lens barely has is not
        // mistaken for a control that does nothing.
        auto *note = new QLabel;
        note->setFont(theme::panelMono(10));
        note->setWordWrap(true);
        note->setVisible(false);
        target->addWidget(note);
        if (p.member == &LensSimulation::angle) {
            toggleLens("Invert focus mask", &LensSimulation::inverted);
            // a way of looking at the picture, not part of the edit
            auto *focusMap = new ToggleRow(QStringLiteral("Show focus map"));
            focusMap->setHelp(QStringLiteral(
                "Lays a map of what the lens keeps sharp over the picture (F). The map is not part of the picture or "
                "the export.\n\n"
                "The picture turns grey, and the tint is stronger the further a part is out of focus:\n"
                "- Untinted parts are sharp.\n"
                "- Blue parts lie behind the focus.\n"
                "- Orange parts lie in front of it.\n\n"
                "With a depth map it shows everything at the focus point's depth, and where the map is inaccurate, "
                "before any blur is drawn. With the focus shape alone the tint follows the shape's fall-off."));
            body->addWidget(focusMap);
            connect(focusMap, &ToggleRow::toggled, this, [this](bool on) { m_doc.setFocusMapShown(on); });
            m_refreshers.push_back([this, focusMap] {
                focusMap->setVisible(m_doc.recipe().lens.usesFocusMask());
                focusMap->setChecked(m_doc.focusMapShown());
            });
            buildFocusMasks(body);
        }
        connect(row, &ParamSlider::valueChanged, this, [this, member = p.member, selected, apertureLimit](double v) {
            if (const PsfInfo *profile = selected(); profile && member == &LensSimulation::apertureF)
                v = nearestApertureStop(v, profile->apertureMin, apertureLimit(*profile));
            edit([&](Recipe &r) {
                if (member == &LensSimulation::signedDefocus) v = LensSimulation::withoutDeadZone(v, r.lens.signedDefocus);
                r.lens.*member = v;
                r.lens.preset = 8;
            });
        });
        m_refreshers.push_back([this, row, note, member = p.member, key = p.key, baseHelp = p.help, selected, defaultAperture, defaultFocus, sceneFocus, apertureLimit, depthSetsBlur] {
            const LensSimulation &l = m_doc.recipe().lens;
            const auto *profile = selected();
            const bool characterControl = member == &LensSimulation::lensAmount || member == &LensSimulation::bokehGain ||
                member == &LensSimulation::offAxisGain || member == &LensSimulation::distortionGain ||
                member == &LensSimulation::chromaticGain || member == &LensSimulation::glareGain ||
                member == &LensSimulation::castGain || member == &LensSimulation::diffractionGain ||
                member == &LensSimulation::starGain || member == &LensSimulation::starThreshold ||
                member == &LensSimulation::focusGain;
            bool profileControl = characterControl || member == &LensSimulation::apertureF || member == &LensSimulation::focusMetres ||
                                  member == &LensSimulation::signedDefocus || member == &LensSimulation::pupilShading ||
                                  member == &LensSimulation::vignetting;
            const bool ringControl = member == &LensSimulation::softFocus;
            bool customControl = member == &LensSimulation::blades || member == &LensSimulation::curve ||
                                 member == &LensSimulation::edge || member == &LensSimulation::center ||
                                 member == &LensSimulation::soft || member == &LensSimulation::cat ||
                                 member == &LensSimulation::swirl || member == &LensSimulation::field ||
                                 member == &LensSimulation::aberration || member == &LensSimulation::diffusion ||
                                 member == &LensSimulation::customVignetting;
            const bool maskControl = member == &LensSimulation::size || member == &LensSimulation::aspect ||
                                     member == &LensSimulation::angle || member == &LensSimulation::falloff ||
                                     member == &LensSimulation::field;
            const bool outerControl = member == &LensSimulation::falloffAspect || member == &LensSimulation::falloffAngle;
            // the focus shape's own: gone while there is none (Focus shape off)
            const bool shapeSize = member == &LensSimulation::size || member == &LensSimulation::aspect ||
                                   member == &LensSimulation::angle || member == &LensSimulation::falloff;
            const bool advancedLight = member == &LensSimulation::boost || member == &LensSimulation::threshold ||
                                       member == &LensSimulation::knee || member == &LensSimulation::saturation;
            const bool simpleLight = member == &LensSimulation::highlightBoost ||
                                     member == &LensSimulation::highlightThreshold;
            const bool starControl = member == &LensSimulation::starGain || member == &LensSimulation::starThreshold;
            const bool blurControl = member == &LensSimulation::amount || member == &LensSimulation::radius;
            // The depth map's sliders while it sets the blur outside the focus
            // shape. It knows what lies behind and in front, and how far, so
            // Background / foreground gives way to it.
            const bool depthControl = member == &LensSimulation::depthField || member == &LensSimulation::depthRange;
            const bool shapeControl = member == &LensSimulation::signedDefocus;
            const bool byDepth = (depthControl || shapeControl) && depthSetsBlur();
            // A depth map that gives real distances knows where the focus
            // lies: Profile focus distance gives way to it.
            const bool sceneDistance = member == &LensSimulation::focusMetres && sceneFocus() > 0;
            row->setVisible((!ringControl || (profile && profile->softFocusRing)) && (!profileControl || profile) && (!customControl || !profile) &&
                            (!maskControl || l.usesFocusMask()) && (!shapeSize || l.usesFocusShape()) &&
                            (!outerControl || (l.usesFocusShape() && !l.falloffLocked)) && (!advancedLight || l.advancedHighlights) &&
                            (!simpleLight || !l.advancedHighlights) && (!blurControl || !profile || l.advancedBlur) &&
                            (!starControl || l.stars) &&
                            (!depthControl || byDepth) && (!shapeControl || !byDepth) && !sceneDistance);
            // The Custom Lens without its blur keeps only its softness, glow
            // and vignetting: the blur's sliders stay as set, without effect.
            // What else turns a row off follows.
            row->setEnabled(profile || l.addBlur || member == &LensSimulation::aberration ||
                            member == &LensSimulation::diffusion || member == &LensSimulation::customVignetting);
            // With an optical profile they shape the aperture set by Profile
            // aperture, so they sit under it; the Custom Lens has no such
            // slider and shows them at the top of the panel's sliders.
            if (member == &LensSimulation::rotation || member == &LensSimulation::squeeze) row->setSubItem(profile != nullptr);
            if (profile && (member == &LensSimulation::apertureF || member == &LensSimulation::focusMetres)) {
                const bool f = member == &LensSimulation::apertureF;
                const double lo = f ? profile->apertureMin : profile->focusMin;
                // The focus distance reaches beyond the profile's traced
                // ones: the blur shrinks with the distance (lensBlurScale).
                const double hi = f ? apertureLimit(*profile) : std::max(profile->focusMax, lensFocusFar);
                row->setRange(lo, std::max(lo + 0.001, hi));
                row->setEnabled(lo < hi);
                row->setDefault(f ? defaultAperture(*profile) : defaultFocus(*profile));
            }
            if (profile && member == &LensSimulation::signedDefocus) row->setEnabled(!l.characterOnly());
            if (member == &LensSimulation::focusMetres) {
                QString help = QString::fromUtf8(baseHelp);
                if (depthSetsBlur())
                    help += QStringLiteral("\n\n"
                                           "With a depth map without metres this is the distance to the focus point, "
                                           "and it sets how large the blur is at every depth. Set it to the real "
                                           "distance first, and use Depth range only to make the scene's depth count "
                                           "for more or less than that. Too short a distance blurs everything off the "
                                           "focus far more than the real lens would.");
                row->setHelp(help);
            }
            if (profile && member == &LensSimulation::vignetting) {
                // Name the lens's own prediction so 100% has a concrete meaning.
                const QString id = QString::fromStdString(l.profileId);
                const auto slice = psf::isReady(id) ? psf::slice(id, l.apertureF, l.focusMetres, l.softFocus / 100) : nullptr;
                QString help = QString::fromUtf8(baseHelp);
                // this lens's own figures, in a paragraph after the list of values
                QStringList own;
                if (slice) own << QStringLiteral("At f/%1 this profile predicts %2 EV in the corners.")
                                      .arg(l.apertureF, 0, 'g', 3).arg(slice->cornerEV, 0, 'f', 2);
                if (!l.wholeImage) own << QStringLiteral("Outside the focus area it darkens only what lies around the sharp area.");
                if (!own.isEmpty()) help += QStringLiteral("\n\n") + own.join(QLatin1Char(' '));
                row->setHelp(lensTooltip(key, help));
            }
            // Each slider's default, the value a reset returns to and the dot
            // measures against, is the one the picture starts with here.
            if (member == &LensSimulation::amount || member == &LensSimulation::radius) {
                const bool physical = profile != nullptr; // advanced blur starts at the physical blur
                row->setDefault(member == &LensSimulation::amount ? (physical ? 100 : LensSimulation{}.amount)
                                                                  : (physical ? LensSimulation::simpleRadiusCap
                                                                              : LensSimulation{}.radius));
            }
            if (profile && member == &LensSimulation::pupilShading)
                row->setDefault(profile->defaultPupilShading);
            if (profile && characterControl) {
                // A characteristic the profile has no data for stays off.
                const LensCharacter &c = profile->character;
                const bool data = member == &LensSimulation::distortionGain ? !c.distortion.empty()
                                : member == &LensSimulation::chromaticGain ? !c.lateralRed.empty()
                                : member == &LensSimulation::glareGain ? c.veilingGlare > 0
                                : member == &LensSimulation::castGain ? c.hasCast()
                                : member == &LensSimulation::starGain || member == &LensSimulation::starThreshold
                                    ? c.hasPupil && c.blades >= 3 : true;
                // Outside the focus area leaves the sharp area as it was, so
                // the lens's own in-focus softness has nowhere to apply.
                const bool applies = member != &LensSimulation::focusGain || l.wholeImage;
                // without added blur there is no defocus to scale
                const bool blurs = member != &LensSimulation::bokehGain || !l.characterOnly();
                row->setEnabled(data && applies && blurs);
                QString help = QString::fromUtf8(baseHelp);
                // why it has no effect, in the short text too; this lens's values in the full one
                QString status;
                if (!data) status = QStringLiteral("This profile has no data for it, so it has no effect.");
                else if (!blurs) status = QStringLiteral("It has no effect while Out-of-focus blur is off.");
                else if (!applies) status = QStringLiteral("It applies only with Apply lens to Entire image.");
                else if (member == &LensSimulation::distortionGain)
                    help += QStringLiteral("\n\n"
                        "This lens has %1% in the corners.").arg(100 * c.distortion.back(), 0, 'f', 2);
                else if (member == &LensSimulation::starGain)
                {
                    help += QStringLiteral("\n\n"
                        "This lens has %1 blades, which draw %2 spikes.").arg(c.blades).arg(c.blades % 2 ? 2 * c.blades : c.blades);
                    // how far a typical lamp lay above clipping in this photograph
                    if (const auto &resolved = m_doc.resolvedRecipe()) {
                        const auto &r = resolved->lens;
                        const double clip = lensClipLuminance(r.photoFNumber, r.photoShutter, r.photoIso);
                        if (clip > 0)
                            help += QStringLiteral(" This photograph clips at %1 cd/m2, so a lamp of 50,000 cd/m2, the upper bound, lay %2 stops above it.")
                                        .arg(clip, 0, 'g', 3).arg(std::log2(lensLampLuminance / clip), 0, 'f', 1);
                    }
                }
                else if (member == &LensSimulation::glareGain)
                    help += QStringLiteral("\n\n"
                        "This lens spreads %1% of the light.").arg(100 * c.veilingGlare, 0, 'f', 2);
                row->setHelp(lensTooltip(key, help, status));
            }
            if (advancedLight && member != &LensSimulation::saturation) {
                // what the simple boost at 100 % does to this picture
                LensSimulation simple = l;
                simple.advancedHighlights = false;
                simple.highlightBoost = 100;
                if (const auto &resolved = m_doc.resolvedRecipe()) {
                    simple.scene = resolved->lens.scene;
                    simple.printContrastRatio = resolved->lens.printContrastRatio;
                }
                row->setDefault(member == &LensSimulation::boost ? std::clamp(simple.boostEV(), 0.0, 4.0)
                                : member == &LensSimulation::threshold ? std::clamp(simple.thresholdEV(), -6.0, 6.0)
                                                                       : simple.kneeEV());
            }
            {
                const QString text = profile && !row->isHidden() ? lensNote(member, *profile) : QString();
                note->setText(text);
                note->setVisible(!text.isEmpty());
                note->setEnabled(row->isEnabled());
            }
            row->setValue(l.*member);
            const bool polygon = member == &LensSimulation::blades || member == &LensSimulation::curve
                              || member == &LensSimulation::rotation;
            if (polygon) row->setEnabled(profile || (l.shape == 1 && l.addBlur));
        });
    }
}

QString Inspector::lensNote(double LensSimulation::*member, const PsfInfo &profile) const
{
    const Recipe &r = m_doc.recipe();
    LensSimulation l = r.lens;
    // the photograph's metadata the renderer fills in (never saved)
    if (const auto &resolved = m_doc.resolvedRecipe()) {
        l.photoFocal35 = resolved->lens.photoFocal35;
        l.photoShortEdgePx = resolved->lens.photoShortEdgePx;
        l.sceneFocusMetres = resolved->lens.sceneFocusMetres;
    }
    // Sharp area from the focus shape and the depth map, for a picture that has one.
    const bool byDepth = l.sharpFrom == 1 && l.usesFocusMask() && !depthMapFile(m_doc.filePath()).isEmpty();
    if (!byDepth) l.sceneFocusMetres = 0;
    // A patent example slower than its name on the axis (designs.json
    // axialLimit): said at the apertures it does not reach.
    if (member == &LensSimulation::apertureF && profile.axialLimitF > 0 && l.apertureF < profile.axialLimitF - 1e-6)
        return QStringLiteral("The patent example this lens is traced from passes its whole bundle on the axis only "
                              "from approx. f/%1. At wider settings its outer rays are lost, so the lens renders "
                              "approximately as at f/%1 there, not as at the set f-number.")
            .arg(profile.axialLimitF, 0, 'g', 3);
    // An aperture smaller than the lens itself had (library.json ownApertures): Profile
    // aperture runs as far as lenses for the format stop down, and says so there.
    if (member == &LensSimulation::apertureF && profile.ownApertureSmallest > 0 &&
        l.apertureF > profile.ownApertureSmallest * 1.01) {
        const QString own = QString::number(profile.ownApertureSmallest, 'g', 3);
        if (profile.ownApertureWidest >= profile.ownApertureSmallest * 0.99)
            return QStringLiteral("The lens itself had one fixed stop of approx. f/%1. A smaller aperture shows what a smaller "
                                  "stop in the same lens would give.").arg(own);
        return QStringLiteral("The lens itself stopped down no further than f/%1. A smaller aperture shows what a smaller "
                              "stop in the same lens would give.").arg(own);
    }
    // A lens still being traced has no values yet; the GUI does not wait for it.
    if (!psf::isReady(QString::fromStdString(l.profileId)))
        return member ? QString() : QStringLiteral("Tracing this lens from its prescription. Its values follow.");
    const auto slice = psf::slice(QString::fromStdString(l.profileId), l.apertureF, l.focusDistance(), l.softFocus / 100);
    if (!slice || slice->data.empty()) {
        // A lens that could not be traced says why, instead of drawing nothing.
        const QString why = psf::traceError(QString::fromStdString(l.profileId));
        if (member || why.isEmpty()) return {};
        return QStringLiteral("This lens could not be traced or read\t\t%1").arg(why);
    }
    const LensCharacter &c = slice->character;
    double frameLong = r.frameLongMM(), frameShort = r.frameShortMM();
    if (const ProfilePack *film = m_doc.filmPack())
        std::tie(frameLong, frameShort) = film->isGlassPlate() ? r.plateFrameMM() : film->frame(frameLong, frameShort);
    if (frameLong <= 0 || frameShort <= 0) { frameLong = 36; frameShort = 24; }
    auto num = [](double v, int digits = 2) { return QString::number(v, 'g', digits); };
    auto pct = [](double v) {
        return QString::number(v, 'f', std::abs(v) >= 10 ? 0 : std::abs(v) >= 1 ? 1 : std::abs(v) >= 0.1 ? 2 : 3);
    };
    // the atlas slice: header, field and defocus nodes, then per cell its support (.x)
    const int nf = int(slice->data[0].x), nd = int(slice->data[0].y), taps = int(slice->data[0].w);
    const int na = int(slice->data[1].y);
    const int bounds = 1 + nf + nd + (na > 1 ? na : 0);
    auto axisSupport = [&](double d) {
        int lo = 0;
        while (lo + 1 < nd - 1 && slice->data[1 + nf + lo + 1].x <= d) ++lo;
        const int hi = std::min(lo + 1, nd - 1);
        const double a = slice->data[1 + nf + lo].x, b = slice->data[1 + nf + hi].x;
        const double t = hi > lo ? std::clamp((d - a) / (b - a), 0.0, 1.0) : 0.0;
        return (1 - t) * slice->data[bounds + lo].x + t * slice->data[bounds + hi].x;
    };
    // No member: the lens's sharpness in focus, under its description
    // (LensSharpness). The traced in-focus spots give the MTF at each field
    // position, the three colour channels weighted as luminance and averaged
    // over eight directions; with Entire image the iris's diffraction MTF
    // multiplies it. MTF50 is where contrast falls to half. The verdict is
    // for its average over the picture's area, because a lens is sharpest at
    // the centre; the centre, halfway and corner values are given under it.
    if (member == nullptr) {
        if (taps <= 0) return {};
        const double formatDiagonal = lensFormatDiagonal(l, slice->diagonalMm, frameLong, frameShort);
        const double focusGain = l.characterGain(&LensSimulation::focusGain);
        if (l.wholeImage && focusGain <= 0 && l.characterGain(&LensSimulation::diffractionGain) <= 0)
            return QStringLiteral("Sharpness: as photographed\t\tSoftness in focus and Diffraction are 0%, so the "
                "sharp area keeps the photograph's own detail. The lens's other characteristics still apply.");
        lenssharp::Setup setup;
        // mm on the chosen format per unit of the slice's spot coordinates
        setup.toMm = slice->supportPerDiagonal * lensSharpScale(l, slice->diagonalMm, slice->focalLengthMm) *
                     formatDiagonal * (l.wholeImage ? focusGain : 1);
        setup.offAxis = l.characterGain(&LensSimulation::offAxisGain);
        setup.frameLong = frameLong;
        setup.frameShort = frameShort;
        // Diffraction as Entire image applies it, also outside the focus area, whose
        // line says what Entire image would give.
        const double diffractionGain = l.characterGain(&LensSimulation::diffractionGain);
        const bool diffraction = diffractionGain > 0;
        if (diffraction) {
            double focal = slice->focalLengthMm * formatDiagonal / std::max(slice->diagonalMm, 1e-6);
            if (l.photoFocal35 > 0) focal = l.photoFocal35 * formatDiagonal / std::hypot(36.0, 24.0);
            const double distance = l.focusDistance() * 1000;
            setup.working = l.apertureF * (1 + (distance > focal * 1.01 ? focal / (distance - focal) : 0)) * diffractionGain;
        }
        const double shortSide = std::min(frameLong, frameShort) * formatDiagonal / std::hypot(frameLong, frameShort);
        // The photo's sensor: its pixels, each the width of its pitch, pass contrast as sinc(pi nu p) and
        // record nothing finer than the Nyquist limit of half a line pair per pixel. The lens that took
        // the photograph, Bayer demosaicing and any anti-aliasing filter soften it further; not counted,
        // so the value of the lens and the pixels together is a ceiling.
        const double nyquist = l.photoShortEdgePx / 2; // line pairs per picture height
        // Measured once per setting: the panel refreshes far more often than the lens changes.
        struct Measured { uint64_t content = 0; lenssharp::Setup setup; double shortSide = 0, nyquist = 0;
                          lenssharp::Sharpness sharp; double withSensor = 0; bool valid = false; };
        static Measured kept;
        if (!kept.valid || kept.content != slice->content || !(kept.setup == setup) || kept.shortSide != shortSide ||
            kept.nyquist != nyquist) {
            kept = {slice->content, setup, shortSide, nyquist, lenssharp::measure(*slice, setup), 0, true};
            if (nyquist > 0 && !kept.sharp.noBlur && kept.sharp.centre > 0) {
                const lenssharp::Curve centre(*slice, 0, setup);
                const double pitch = shortSide / l.photoShortEdgePx; // mm per pixel on the chosen format
                auto both = [&](double f) {
                    const double x = 3.14159265358979 * f * pitch;
                    return centre(f) * (x < 1e-9 ? 1.0 : std::abs(std::sin(x) / x));
                };
                kept.withSensor = std::min(lenssharp::half(both, std::min(lenssharp::kLimit, nyquist / shortSide)) * shortSide, nyquist);
            }
        }
        const lenssharp::Sharpness &sharp = kept.sharp;
        // A model whose in-focus spot has no blur of its own (a look model's
        // sharp core, an idealized design) has no sharpness to estimate: only
        // diffraction softens it, and a real lens of its kind is softer. Its
        // line says so and gives no value.
        const bool noBlur = sharp.noBlur;
        if (!noBlur && sharp.centre <= 0) return {};
        auto lpph = [](double v) { return QLocale(QLocale::English).toString(qRound(v)); };
        QStringList detail;
        // rough bands in line pairs per picture height (README, Sharpness of the lens in focus)
        const double perHeight = sharp.average * shortSide;
        const QString verdict = noBlur && l.wholeImage && focusGain <= 0 ? QStringLiteral("diffraction only")
                              : noBlur ? QStringLiteral("not modelled")
                              : QString::fromLatin1(lenssharp::verdict(perHeight));
        const QString value = noBlur ? QString() : QStringLiteral("%1 lp/ph").arg(lpph(perHeight));
        if (noBlur && l.wholeImage && focusGain <= 0) {
            detail << QStringLiteral("Softness in focus is 0%, so only diffraction softens the sharp area.");
        } else if (noBlur) {
            detail << QStringLiteral("This model draws what is in focus at the centre without blur of its own. Only "
                "diffraction softens it, so there is no lens sharpness to estimate. A real lens "
                                     "of this kind is softer. Its character shows off the axis and out of focus.");
        } else {
            const QString at = QStringLiteral("f/%1%2").arg(num(l.apertureF, 3))
                                   .arg(diffraction ? QStringLiteral(", with diffraction") : QString());
            if (setup.offAxis > 0)
                detail << QStringLiteral("This is MTF50 averaged over the picture at %1. It is %2 lp/ph at the centre, %3 halfway "
                                         "to the corners and %4 in the corners.")
                              .arg(at, lpph(sharp.centre * shortSide), lpph(sharp.halfway * shortSide), lpph(sharp.corner * shortSide));
            else
                detail << QStringLiteral("This is MTF50 at %1. Off-axis aberrations is at 0%, so the whole picture has the "
                                         "centre's value.").arg(at);
            detail << QStringLiteral("The average is %1 lp/mm on this format.").arg(num(sharp.average, 3));
            if (nyquist > 0)
                detail << QStringLiteral("This photograph's pixels show at most %1 lp/ph, at %2 px high. The lens and the pixels "
                                         "together give at most %3 lp/ph at the centre.")
                              .arg(lpph(nyquist), lpph(l.photoShortEdgePx), lpph(kept.withSensor));
        }
        // how far to trust the number
        if (profile.category == QStringLiteral("patent-simulation"))
            detail << QStringLiteral("This is an estimate from the patent design. Production lenses are usually softer.");
        else if (profile.category == QStringLiteral("published-prescription"))
            detail << QStringLiteral("This is an estimate from a published prescription. Production lenses are usually "
                "softer.");
        else if (profile.category == QStringLiteral("historical-reconstruction"))
            detail << QStringLiteral("This is an estimate from a reconstruction, because no prescription of the lens survives. "
                                     "The lens as it was made was probably softer.");
        else if (profile.category == QStringLiteral("artistic"))
            detail << QStringLiteral("This is a look model, not a traced lens.");
        else
            detail << QStringLiteral("This is an idealized model, not a measured lens.");
        // Outside the focus area leaves the sharp area as the camera recorded it: the lens's
        // value is what Entire image would give it.
        if (!l.wholeImage) {
            if (!noBlur)
                detail.prepend(QStringLiteral("Outside the focus area leaves the sharp area as photographed. With Apply lens to "
                                              "Entire image this lens would draw it %1, at %2.").arg(verdict, value));
            else
                detail.prepend(QStringLiteral("Outside the focus area leaves the sharp area as photographed."));
            return QStringLiteral("Sharpness: as photographed\t\t%1").arg(detail.join(QLatin1Char('\n')));
        }
        return QStringLiteral("Estimated sharpness: %1\t%2\t%3").arg(verdict, value, detail.join(QLatin1Char('\n')));
    }
    const double gain = l.characterGain(member);
    // The out-of-focus blur's diameter at the centre, % of the long edge, and
    // whether Maximum radius limits it. With a depth map each point has its
    // own defocus: this is the far background's, a point at infinity, as
    // Depth range scales it.
    const auto blurDiameter = [&](bool &limited) {
        const double b = std::max(l.characterGain(&LensSimulation::bokehGain), 0.01);
        const double defocus = byDepth ? -std::min(l.depthRange / 100, 1.0) : l.signedDefocus;
        const double scale = lensBlurScale(l, slice->diagonalMm, slice->focalLengthMm, slice->apertureMax, slice->focusMin,
                                           slice->focusMax, frameLong, frameShort, int(frameLong * 100), int(frameShort * 100));
        const double perSupport = slice->supportPerDiagonal * std::hypot(frameLong, frameShort) / frameLong * 100;
        // Maximum radius is the largest blur drawn (SetupBuilder, lens_bokeh).
        const double cap = (l.physical() ? LensSimulation::simpleRadiusCap : l.radius) * l.strength() / 100;
        const double wanted = perSupport * scale * l.strength() / 100;
        // the spot lens_bokeh.comp draws (LensSpot, which flxlens-audit checks every lens with)
        lensspot::Scales scales;
        scales.sharp = perSupport * lensSharpScale(l, slice->diagonalMm, slice->focalLengthMm) *
                       std::max(l.characterGain(&LensSimulation::focusGain), 1e-6);
        scales.defocus = std::min(cap, wanted);
        scales.over = wanted > scales.defocus && scales.defocus > 0 ? wanted / scales.defocus : 1;
        scales.bokeh = b;
        const lensspot::Spot spot = lensspot::spot(*slice, 0, std::abs(defocus), defocus < 0 ? -1 : 1, scales);
        limited = spot.limited;
        return 2 * spot.extent;
    };
    if (member == &LensSimulation::bokehGain) {
        if (!byDepth && std::abs(l.signedDefocus) < 1e-6) return QStringLiteral("Background / foreground is 0, so "
                                                                                "there is no defocus blur.");
        bool limited = false;
        const double diameter = blurDiameter(limited);
        QString text = QStringLiteral("%1 blur at the centre: Ø %2% of the long edge")
                           .arg(byDepth ? QStringLiteral("Far background")
                                        : l.signedDefocus < 0 ? QStringLiteral("Background") : QStringLiteral("Foreground"))
                           .arg(pct(diameter));
        if (limited) text += QStringLiteral(" (limited by Maximum radius)");
        text += QStringLiteral(".");
        if (l.sceneFocusMetres > 0)
            text += QStringLiteral(" Focus at %1 m, from the depth map.").arg(num(l.sceneFocusMetres, 3));
        return text;
    }
    // A depth map without metres (a long lens) leaves the distance to this
    // slider, and with it the size of the blur at every depth: said here, so
    // the distance is set before Depth range is reached for.
    if (member == &LensSimulation::focusMetres && byDepth && !(l.sceneFocusMetres > 0) && !l.characterOnly()) {
        bool limited = false;
        const double diameter = blurDiameter(limited);
        return QStringLiteral("This picture's depth map gives no metres, so set the distance to the focus point here. "
                              "Far background blur at %1 m: Ø %2% of the long edge%3.")
            .arg(num(l.focusMetres, 3), pct(diameter),
                 limited ? QStringLiteral(" (limited by Maximum radius)") : QString());
    }
    if (member == &LensSimulation::diffractionGain) {
        const double formatDiagonal = lensFormatDiagonal(l, slice->diagonalMm, frameLong, frameShort);
        double focal = slice->focalLengthMm * formatDiagonal / std::max(slice->diagonalMm, 1e-6);
        if (l.photoFocal35 > 0) focal = l.photoFocal35 * formatDiagonal / std::hypot(36.0, 24.0);
        const double distance = l.focusDistance() * 1000;
        const double m = distance > focal * 1.01 ? focal / (distance - focal) : 0;
        const double airy = 2.44 * 0.58756 * l.apertureF * (1 + m) * gain; // diameter, um, green
        return QStringLiteral("The Airy disc is Ø %1 µm at f/%2 on this format, %3% of the diagonal.")
            .arg(num(airy, 3)).arg(num(l.apertureF, 3)).arg(pct(airy / 10 / formatDiagonal));
    }
    if (member == &LensSimulation::starGain && c.hasPupil && c.blades >= 3)
    {
        // Rounded blades straighten as the lens stops down (curvatureAt).
        const bool straightened = c.bladeCurvature > 0 &&
                                  c.curvatureAt(l.apertureF, slice->apertureMin) < 0.5 * c.bladeCurvature;
        return QStringLiteral("%1 %2 blades%3: %4 spikes.")
            .arg(c.blades).arg(c.bladeCurvature > 0 ? QStringLiteral("rounded") : QStringLiteral("straight"))
            .arg(straightened ? QStringLiteral(", nearly straight at f/%1").arg(num(l.apertureF, 3)) : QString())
            .arg(c.blades % 2 ? 2 * c.blades : c.blades);
    }
    if (member == &LensSimulation::distortionGain && !c.distortion.empty())
        return QStringLiteral("Corners: %1% (%2).")
            .arg(pct(100 * c.distortion.back() * gain))
            .arg(c.distortion.back() < 0 ? QStringLiteral("barrel") : QStringLiteral("pincushion"));
    if (member == &LensSimulation::chromaticGain && !c.lateralRed.empty())
        return QStringLiteral("Corners: red %1%, blue %2% of the half diagonal from green.")
            .arg(pct(100 * c.lateralRed.back() * gain)).arg(pct(100 * c.lateralBlue.back() * gain));
    if (member == &LensSimulation::glareGain && c.veilingGlare > 0)
        return QStringLiteral("%1% of the light spread as veiling glare%2.")
            .arg(pct(100 * c.veilingGlare * gain))
            .arg(c.veilingGlare < 0.005 ? QStringLiteral(" (a coated lens, barely visible)") : QString());
    if (member == &LensSimulation::castGain && c.hasCast())
        return QStringLiteral("Transmission red %1, blue %2 of green.")
            .arg(num(1 + (c.cast[0] / c.cast[1] - 1) * gain, 3)).arg(num(1 + (c.cast[2] / c.cast[1] - 1) * gain, 3));
    if (member == &LensSimulation::vignetting)
        return QStringLiteral("Corners: %1 EV.").arg(num(slice->cornerEV * l.vignetting / 100 * l.lensAmount / 100, 2));
    if (member == &LensSimulation::softFocus && taps > 0) {
        // the in-focus spot on axis (field 0, defocus 0), green
        int focus = 0;
        for (int d = 0; d < nd; ++d) if (std::abs(slice->data[1 + nf + d].x) < 1e-6) focus = d;
        const size_t base = size_t(slice->data[0].z) + (size_t(focus) * 3 + 1) * size_t(taps);
        double mass = 0, moment = 0;
        for (int i = 0; i < taps && base + i < slice->data.size(); ++i) {
            const Vec4 &v = slice->data[base + i];
            if (v.z <= 0) continue;
            const double x = v.x / v.z, y = v.y / v.z;
            mass += v.z;
            moment += v.z * (x * x + y * y);
        }
        if (mass <= 0) return {};
        const double rms = std::sqrt(moment / mass) * slice->supportPerDiagonal * 2 *
                           lensSharpScale(l, slice->diagonalMm, slice->focalLengthMm) * 100;
        return QStringLiteral("In focus at f/%1: glow of %2% of the half diagonal (RMS).")
            .arg(num(l.apertureF, 3)).arg(pct(rms));
    }
    return {};
}

// MARK: - Crop & Straighten

void Inspector::buildCrop()
{
    auto *section = new Section(QStringLiteral("Crop & Straighten"),
                                QStringLiteral("The print's shape. The film is exposed and developed whole; the meters "
                                               "read only what the crop keeps."));
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();
    // the crop's buttons: an icon, with its name where it has one; on, the accent
    auto button = [](const QString &text, const QString &help, icons::Icon icon, bool checkable = false) {
        auto *b = new QToolButton;
        b->setText(text);
        b->setIcon(icons::icon(icon));
        b->setIconSize(QSize(theme::px(16), theme::px(16)));
        b->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        b->setToolTip(help);
        b->setCheckable(checkable);
        b->setCursor(Qt::PointingHandCursor);
        b->setFont(theme::panelLabel());
        b->setStyleSheet(QStringLiteral("QToolButton { background: transparent; color: #d8d8d8; border: none;"
                                        " border-radius: %2px; padding: %3px %4px; }"
                                        "QToolButton:checked { background: %1; color: white; }"
                                        "QToolButton:hover:!checked { background: #3a3a3a; }"
                                        "QToolButton:disabled { color: #666; }")
                             .arg(theme::accent().name())
                             .arg(theme::px(6))
                             .arg(theme::px(3))
                             .arg(theme::px(5)));
        return b;
    };

    auto *first = new QWidget;
    auto *firstRow = new QHBoxLayout(first);
    firstRow->setContentsMargins(0, 1, 0, 1);
    firstRow->setSpacing(theme::px(6));
    auto *crop = button(QStringLiteral("Crop"),
                        QStringLiteral("Show the whole frame with the crop on it, to drag its corners and edges "
                                       "(Ctrl+R)."), icons::Icon::Crop, true);
    connect(crop, &QToolButton::clicked, this, [this](bool on) { m_doc.setCropping(on); });
    auto *aspect = new Choice({});
    for (CropAspect a : cropAspects())
        aspect->addItem(QString::fromStdString(cropAspectName(a)), int(a));
    aspect->setHelp(tips::text(QStringLiteral(
        "The crop's proportions. A fixed proportion follows the picture's orientation, so 5:4 on a landscape "
        "picture is 4:5 on an upright one."), QStringLiteral(
        "The crop's proportions. Original keeps the frame's own; Free has none. A fixed proportion follows the "
        "picture's orientation, so 5:4 on a landscape picture is 4:5 on an upright one, with the long side of the "
        "crop along the long side of the picture. The button beside it stands the crop up or lays it down.")));
    connect(aspect, &Choice::chosen, this, [this](const QVariant &v) { m_doc.setCropAspect(CropAspect(v.toInt())); });
    auto *swap = button(QString(), QStringLiteral("Stand the crop up, or lay it down."), icons::Icon::SwapAspect);
    connect(swap, &QToolButton::clicked, this, [this] { m_doc.swapCropOrientation(); });
    firstRow->addWidget(crop);
    firstRow->addWidget(aspect, 1);
    firstRow->addWidget(swap);
    body->addWidget(first);

    // a custom aspect's sides, as the crop stands
    auto *custom = new QWidget;
    auto *customRow = new QHBoxLayout(custom);
    customRow->setContentsMargins(0, 1, 0, 1);
    customRow->setSpacing(theme::px(4));
    auto side = [](void) {
        auto *field = new QLineEdit;
        field->setFixedWidth(theme::px(56));
        field->setFont(theme::panelLabel());
        auto *validator = new QDoubleValidator(0.01, 100000, 3, field);
        validator->setNotation(QDoubleValidator::StandardNotation);
        field->setValidator(validator);
        return field;
    };
    auto *customWidth = side(), *customHeight = side();
    auto *colon = new QLabel(QStringLiteral(":"));
    colon->setFont(theme::panelLabel());
    customRow->addWidget(customWidth);
    customRow->addWidget(colon);
    customRow->addWidget(customHeight);
    customRow->addStretch(1);
    auto setCustom = [this, customWidth, customHeight] {
        const double w = QLocale().toDouble(customWidth->text()), h = QLocale().toDouble(customHeight->text());
        if (w > 0 && h > 0)
            m_doc.setCustomAspect(w, h);
    };
    connect(customWidth, &QLineEdit::editingFinished, this, setCustom);
    connect(customHeight, &QLineEdit::editingFinished, this, setCustom);
    body->addWidget(custom);

    auto *second = new QWidget;
    auto *secondRow = new QHBoxLayout(second);
    secondRow->setContentsMargins(0, 1, 0, 1);
    secondRow->setSpacing(theme::px(6));
    auto *left = button(QString(), QStringLiteral("Turn a quarter to the left (Ctrl+[)."), icons::Icon::RotateLeft);
    auto *right = button(QString(), QStringLiteral("Turn a quarter to the right (Ctrl+])."), icons::Icon::RotateRight);
    auto *mirror = button(QString(), QStringLiteral("Mirror left to right."), icons::Icon::FlipAcross);
    auto *mirrorUp = button(QString(), QStringLiteral("Mirror top to bottom."), icons::Icon::FlipUpDown);
    auto *level = button(QStringLiteral("Level"),
                         QStringLiteral("Draw a line on the picture along a horizon, or along an upright, and the "
                                        "picture is levelled to it."), icons::Icon::Level, true);
    connect(left, &QToolButton::clicked, this, [this] { m_doc.turn(false); });
    connect(right, &QToolButton::clicked, this, [this] { m_doc.turn(true); });
    connect(mirror, &QToolButton::clicked, this, [this] { m_doc.flip(true); });
    connect(mirrorUp, &QToolButton::clicked, this, [this] { m_doc.flip(false); });
    connect(level, &QToolButton::clicked, this, [this](bool on) { m_doc.setLevelling(on); });
    for (QToolButton *b : {left, right, mirror, mirrorUp})
        secondRow->addWidget(b);
    secondRow->addStretch(1);
    secondRow->addWidget(level);
    body->addWidget(second);

    auto *straighten = new ParamSlider(QStringLiteral("Straighten"), -FrameGeometry::maxStraighten,
                                       FrameGeometry::maxStraighten, 0, 1, QStringLiteral("°"));
    straighten->setHelp(QStringLiteral(
        "Levels the picture, turning it clockwise for positive values. The crop shrinks as far as it must to stay "
        "inside the picture, and grows back when you level the other way."));
    connect(straighten, &ParamSlider::valueChanged, this, [this](double v) { m_doc.setStraighten(v); });
    body->addWidget(straighten);

    auto *reset = new LinkButton(QStringLiteral("Reset crop"));
    connect(reset, &QPushButton::clicked, this, [this] { m_doc.resetGeometry(); });
    body->addWidget(reset);

    m_refreshers.push_back([=, this] {
        const FrameGeometry &g = m_doc.recipe().geometry;
        const bool image = m_doc.hasImage();
        crop->setChecked(m_doc.isCropping());
        level->setChecked(m_doc.isLevelling());
        // each proportion named as the crop would stand on this picture
        const std::optional<PointD> frame = m_doc.turnedFrame();
        const bool upright = g.portrait.value_or(frame && frame->y > frame->x);
        // on a glass plate, the plates each proportion is
        const Recipe &rec = m_doc.recipe();
        bool plate = false;
        try {
            plate = m_doc.packs().pack(rec.filmStock).isGlassPlate();
        } catch (const std::exception &) {
        }
        for (int i = 0; i < aspect->combo()->count(); ++i) {
            const CropAspect a = CropAspect(aspect->combo()->itemData(i).toInt());
            QString label = QString::fromStdString(cropAspectLabel(a, upright));
            if (plate) {
                if (a == CropAspect::FourThree) label += QStringLiteral("\t9x12 cm plate");
                else if (a == CropAspect::FiveFour) label += QStringLiteral("\t4x5 and 8x10 plates");
                else if (a == CropAspect::SevenFive) label += QStringLiteral("\t5x7 plate");
            }
            aspect->combo()->setItemText(i, label);
        }
        aspect->setCurrent(int(g.aspect));
        swap->setEnabled(image && g.aspect != CropAspect::Free);
        custom->setVisible(g.aspect == CropAspect::Custom);
        if (!customWidth->hasFocus())
            customWidth->setText(QLocale().toString(g.customWidth, 'g', 6));
        if (!customHeight->hasFocus())
            customHeight->setText(QLocale().toString(g.customHeight, 'g', 6));
        for (QWidget *w : {static_cast<QWidget *>(crop), static_cast<QWidget *>(left), static_cast<QWidget *>(right),
                           static_cast<QWidget *>(mirror), static_cast<QWidget *>(mirrorUp),
                           static_cast<QWidget *>(level)})
            w->setEnabled(image);
        straighten->setValue(g.straighten);
        reset->setEnabled(!g.isIdentity());
    });
}

// MARK: - Film & Paper

void Inspector::buildStocks()
{
    auto *section = new Section(QStringLiteral("Film & Paper"),
                                QStringLiteral("Spectral profiles derived from manufacturer datasheets."));
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();

    auto *film = new StockPicker(QStringLiteral("Film"), stockGroups(m_doc.packs().filmEntries(), true));
    connect(film, &Choice::chosen, this, [this](const QVariant &v) { m_doc.selectFilm(v.toString().toStdString()); });
    // hovering in the open menu shows a film until the menu closes (Settings, Preview)
    connect(film, &Choice::hovered, this, [this](const QVariant &v) {
        if (previewsStockOnHover())
            m_doc.previewFilm(v.toString().toStdString());
    });
    connect(film, &Choice::hoverEnded, this, [this] { m_doc.endStockPreview(); });
    body->addWidget(film);
    // the fork's own stocks say in small text what they are
    auto descriptionLabel = [] {
        auto *label = new QLabel;
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        label->setFont(theme::panelSmall());
        label->setStyleSheet(QStringLiteral("color: %1;").arg(theme::secondary().name()));
        return label;
    };
    auto *filmDescription = descriptionLabel();
    body->addWidget(filmDescription);

    auto *format = new Segmented({QStringLiteral("35 mm"), QStringLiteral("120")});
    format->setHelp(QStringLiteral(
        "Sets the frame size, and with it the pixel pitch that scales grain, halation and coupler diffusion: 36 x 24 "
        "mm on 35 mm, 84 x 56 mm for a 6x9 on 120. The picture is laid on the frame as large as it fits, so a 4:3 "
        "one spans the short side. The same emulsion on 120 shows visibly finer grain than on 35 mm, because the "
        "frame is enlarged less."));
    connect(format, &Segmented::chosen, this,
            [this](int i) { edit([&](Recipe &r) { r.filmFormat = i == 0 ? "35 mm" : "120"; }); });
    auto *formatRow = labelled(QStringLiteral("Film format"), format);
    body->addWidget(formatRow);
    // a lens that does not fit the film: the Lens section's yellow note, here too
    auto misfitLabel = [] {
        auto *label = new QLabel;
        label->setWordWrap(true);
        label->setTextFormat(Qt::PlainText);
        label->setStyleSheet(QStringLiteral("color: #e3b341;"));
        return label;
    };
    auto *formatMisfit = misfitLabel();
    body->addWidget(formatMisfit);

    // An instant print in place of the format: its own frame, and a choice of
    // the processing temperatures its sheet plots, each its own curves.
    auto *instantNote = note(QString());
    body->addWidget(instantNote);
    // A colour screen plate (the Autochrome) is its own picture: never printed, never backed.
    auto *screenNote = note(QStringLiteral(
        "An Autochrome is a unique positive on glass. It is shown as it appears on a light table or in a diascope, "
        "because it was never printed, and it has no backing, because it was exposed through the glass."));
    body->addWidget(screenNote);
    auto *processingRow = new QWidget;
    auto *processingLayout = new QVBoxLayout(processingRow);
    processingLayout->setContentsMargins(0, theme::px(0), 0, 0);
    body->addWidget(processingRow);
    auto processingBuilt = std::make_shared<std::vector<float>>();
    auto processing = std::make_shared<Segmented *>(nullptr);

    // A glass plate in place of the format: its own size, and whether it has
    // an anti-halation backing.
    QStringList plateLabels;
    for (const PlateFormat &pf : plateFormats)
        plateLabels << QString::fromLatin1(pf.key);
    auto *plateFormat = new Segmented(plateLabels);
    plateFormat->setHelp(tips::text(
        QStringLiteral("Sets the dimensions of the plate's image area. On a larger plate the grain and the halation ring are "
                       "smaller relative to the picture."),
        QStringLiteral("Sets the dimensions of the plate's image area.\n\n- 9x12 cm is 115 x 85 mm.\n- 4x5 inch is 120 x 96 "
                       "mm.\n- 5x7 inch is 170 x 120 mm.\n- 8x10 inch is 245 x 195 mm.\n\nIt sets the pixel pitch in the "
                       "same way as Film format does for film. On a larger plate the grain and the halation ring, which has "
                       "a radius of approx. 2.6 mm regardless of the plate size, are smaller relative to the picture.")));
    connect(plateFormat, &Segmented::chosen, this, [this](int i) {
        if (i < 0 || size_t(i) >= std::size(plateFormats))
            return;
        const std::string key = plateFormats[size_t(i)].key;
        edit([&](Recipe &r) { r.plateFormat = key == "4x5" ? std::nullopt : std::optional<std::string>(key); });
    });
    auto *plateFormatRow = labelled(QStringLiteral("Plate format"), plateFormat);
    body->addWidget(plateFormatRow);
    auto *plateMisfit = misfitLabel();
    body->addWidget(plateMisfit);
    auto *backing = new Segmented({QStringLiteral("None"), QStringLiteral("Backed")});
    backing->setHelp(tips::text(
        QStringLiteral("Backed (the default) shows only a small, diffuse glow around the brightest light sources. None draws "
                       "the halation ring of an unbacked plate."),
        QStringLiteral("**None** is an unbacked plate. Light that the emulsion scatters into the glass beyond the critical angle "
                       "undergoes total internal reflection at the rear surface of the glass and returns to the emulsion as "
                       "a ring around bright points, with a dark gap inside it.\n\n**Backed** (the default) has an anti-halation "
                       "coating on the rear surface that absorbs this light. The residual reflection from the coating "
                       "returns through the glass as a small, diffuse glow around the brightest light sources.")));
    connect(backing, &Segmented::chosen, this, [this](int i) {
        edit([&](Recipe &r) { r.plateBacked = i == 1 ? std::nullopt : std::optional<bool>(false); });
    });
    auto *backingRow = labelled(QStringLiteral("Backing"), backing);
    body->addWidget(backingRow);
    auto *printing = new Segmented({QStringLiteral("Contact"), QStringLiteral("Enlarger")});
    printing->setHelp(tips::text(
        QStringLiteral("Contact (the default) prints the plate's full density range. Enlarger prints it with approx. one "
                       "paper grade higher contrast."),
        QStringLiteral("**Contact** (the default) exposes the paper in contact with the plate under a bare tungsten lamp, as was "
                       "standard practice for plates (approx. 1920), so the paper receives the plate's full measured density "
                       "range.\n\n**Enlarger** is a condenser enlarger. Its lens collects only a small part of the light "
                       "scattered by the silver grains, so the plate prints with approx. 1.3 times its contact density range "
                       "(the Callier effect). This corresponds to approx. one paper grade higher contrast, with coarser "
                       "grain. Mid-grey is unchanged.\n\nSharpness and halation are those of the plate in both modes, "
                       "because the app does not model enlarger lens blur or flare.")));
    connect(printing, &Segmented::chosen, this, [this](int i) {
        edit([&](Recipe &r) { r.contactPrint = i == 0 ? std::nullopt : std::optional<bool>(false); });
    });
    auto *printingRow = labelled(QStringLiteral("Printing"), printing);
    body->addWidget(printingRow);
    auto *intensificationRow = slider(
        QStringLiteral("Intensification"), 1, 2, 1.3, 2, QString(), &Recipe::plateIntensification,
        tips::text(
            QStringLiteral("Multiplies the plate's silver density, as the intensification Lumière recommended after "
                           "reversal did. Higher values give deeper, more saturated colours and darker shadows."),
            QStringLiteral("Multiplies the plate's silver density above the clear glass, as the intensification that "
                           "Lumière recommended after reversal did. The exposure stays as it was, so the whole plate "
                           "grows denser, mid-grey included.\n\n"
                           "Higher values deepen and saturate the colours, darken the shadows and raise the maximum "
                           "density. Lower values give a paler, softer plate, which suits a contrasty subject.\n\n"
                           "- **1.00** is the plate as it came out of reversal processing, with the gradient of 1.0 that "
                           "Thovert measured (1924).\n"
                           "- **1.30** (the default) is a reconstruction, because no intensified plate's curve was "
                           "measured. The plate is calibrated for it: a correctly exposed mid-grey passes 18 % of the "
                           "clear plate's light, so a normally exposed photograph needs no exposure correction.")));
    body->addWidget(intensificationRow);
    auto *ageingRow = slider(
        QStringLiteral("Ageing"), 0, 100, 0, 0, QStringLiteral(" %"), &Recipe::plateAgeing,
        tips::text(
            QStringLiteral("Shows the plate with its dyes aged, as most surviving plates are seen today. At 0 % the "
                           "plate is shown as it was when new."),
            QStringLiteral("Shows the plate with its granules' dyes aged. Their transmittance moves from that of the "
                           "fresh dyes towards that measured on five plates about a century old (Trumpy and Ciortan, "
                           "2025). The silver image stays as it was exposed, and the light table's white stays that "
                           "of the new plate, so the ageing shows as a colour cast.\n\n"
                           "Higher values fade the blue-violet and green granules and yellow the plate, which warms "
                           "the whites and pales the blues. Lower values keep the plate closer to how it looked when "
                           "it was made.\n\n"
                           "- **0 %** (the default) is the plate as new.\n"
                           "- **100 %** is the shape of the measured old granules, a reconstruction, because the "
                           "measurement passes through the silver, the varnish and the starch as well.")));
    body->addWidget(ageingRow);

    auto *sharpness = new Segmented({QStringLiteral("Film"), QStringLiteral("Camera")});
    sharpness->setHelp(tips::text(
        QStringLiteral("Film softens the finest detail as the film would. Camera keeps the camera file's own detail."),
        QStringLiteral("**Film** renders detail as the film does. Scattering inside the emulsion softens the finest detail, and "
                       "development's edge effects lift coarser edges, so on 35 mm a high-resolution file's finest detail "
                       "softens as the film's would.\n\n**Camera** keeps the camera file's own detail, with the film's colour, tone, "
                       "halation and grain.")));
    connect(sharpness, &Segmented::chosen, this, [this](int i) {
        edit([&](Recipe &r) { r.cameraSharpness = i == 1 ? std::optional<bool>(true) : std::nullopt; });
    });
    body->addWidget(labelled(QStringLiteral("Sharpness"), sharpness));

    auto *onPaper = new ToggleRow(QStringLiteral("Print on paper"));
    onPaper->setHelp(QStringLiteral(
        "Off reads the developed film straight off a light table, the way a slide is viewed. Slide stocks default "
        "to that: printing a positive onto RA-4 paper inverts it, which is what a lab would really produce and "
        "almost never what you want."));
    connect(onPaper, &ToggleRow::toggled, this, [this](bool on) { edit([&](Recipe &r) { r.scanFilm = !on; }); });
    body->addWidget(onPaper);

    auto *paper = new StockPicker(QStringLiteral("Paper"), stockGroups(m_doc.packs().paperEntries(), false));
    connect(paper, &Choice::chosen, this, [this](const QVariant &v) { m_doc.selectPaper(v.toString().toStdString()); });
    connect(paper, &Choice::hovered, this, [this](const QVariant &v) {
        if (previewsStockOnHover())
            m_doc.previewPaper(v.toString().toStdString());
    });
    connect(paper, &Choice::hoverEnded, this, [this] { m_doc.endStockPreview(); });
    body->addWidget(paper);
    auto *paperDescription = descriptionLabel();
    body->addWidget(paperDescription);

    auto *reference = new LinkButton(QStringLiteral("Use this film's reference paper"));
    connect(reference, &QPushButton::clicked, this, [this] {
        if (const ProfilePack *f = m_doc.filmPack())
            m_doc.selectPaper(f->targetPrint);
    });
    body->addWidget(reference);

    m_refreshers.push_back([=, this] {
        const Recipe &r = m_doc.recipe();
        // the films Settings leaves in the menu, and the one in use
        film->setGroups(stockGroups(filmmenu::shown(m_doc.packs().filmEntries(), hiddenFilms(), r.filmStock), true));
        film->setCurrent(QString::fromStdString(r.filmStock));
        filmDescription->setText(stockDescription(r.filmStock));
        filmDescription->setVisible(!filmDescription->text().isEmpty());
        format->setCurrent(r.filmFormat == "35 mm" ? 0 : 1);
        sharpness->setCurrent(r.keepsCameraSharpness() ? 1 : 0);
        const ProfilePack *f = m_doc.filmPack();
        const bool instant = f && f->isInstantPrint();
        const bool plate = f && f->halation && f->halation->glassThicknessUm > 0;
        formatRow->setVisible(!instant && !plate);
        instantNote->setVisible(instant);
        plateFormatRow->setVisible(plate);
        const QString misfit = m_lensMisfit ? m_lensMisfit(r) : QString();
        formatMisfit->setText(misfit);
        plateMisfit->setText(misfit);
        formatMisfit->setVisible(!misfit.isEmpty() && !instant && !plate);
        plateMisfit->setVisible(!misfit.isEmpty() && plate);
        const bool screenPlate = f && f->isScreenPlate();
        screenNote->setVisible(screenPlate);
        backingRow->setVisible(plate && !screenPlate);
        printingRow->setVisible(plate && !screenPlate);
        printing->setCurrent(r.contactPrint.value_or(true) ? 0 : 1);
        intensificationRow->setVisible(screenPlate);
        ageingRow->setVisible(screenPlate);
        backing->setCurrent(r.plateBacked.value_or(true) ? 1 : 0);
        for (size_t i = 0; i < std::size(plateFormats); ++i)
            if (r.plateFormatKey() == plateFormats[i].key)
                plateFormat->setCurrent(int(i));
        processingRow->setVisible(instant && f->processing);
        if (instant) {
            const auto [frameLong, frameShort] = f->frame(r.frameLongMM(), r.frameShortMM());
            instantNote->setText(QStringLiteral("A 4x5 instant print, %1 x %2 mm: the film is the print.")
                                     .arg(frameLong, 0, 'f', 0)
                                     .arg(frameShort, 0, 'f', 0));
        }
        if (instant && f->processing) {
            const ProcessingCurves &pc = *f->processing;
            // built again only for a film whose sheet plots other temperatures
            if (*processingBuilt != pc.temperaturesC) {
                *processingBuilt = pc.temperaturesC;
                while (QLayoutItem *item = processingLayout->takeAt(0)) {
                    delete item->widget();
                    delete item;
                }
                QStringList labels;
                for (float t : pc.temperaturesC)
                    labels << QStringLiteral("%1 °F").arg(std::lround(t * 9 / 5 + 32));
                auto *choice = new Segmented(labels);
                choice->setHelp(QStringLiteral(
                    "The temperature the print develops at, in the camera or the holder: the three Polaroid's sheet "
                    "plots it at, 55, 70 and 95 F (13, 21 and 35 C), each its own curves. Its normal is 70 F. The "
                    "exposure stays as you set it, as a meter's would; the sheet's table opens up for cold "
                    "processing and stops down for hot."));
                const std::vector<float> temperatures = pc.temperaturesC;
                const float normal = pc.normalC;
                connect(choice, &Segmented::chosen, this, [this, temperatures, normal](int i) {
                    if (i < 0 || size_t(i) >= temperatures.size())
                        return;
                    const float t = temperatures[size_t(i)];
                    edit([&](Recipe &x) {
                        x.processingTemperature = t == normal ? std::nullopt : std::optional<double>(double(t));
                    });
                });
                processingLayout->addWidget(labelled(QStringLiteral("Processing"), choice));
                *processing = choice;
            }
            // the chosen temperature, or the normal one, as the nearest the sheet plots
            const float t = r.processingTemperature ? float(*r.processingTemperature) : pc.normalC;
            int nearest = 0;
            for (int i = 1; i < int(pc.temperaturesC.size()); ++i)
                if (std::abs(pc.temperaturesC[size_t(i)] - t) < std::abs(pc.temperaturesC[size_t(nearest)] - t))
                    nearest = i;
            if (*processing)
                (*processing)->setCurrent(nearest);
        }
        onPaper->setVisible(!instant && !screenPlate);
        const bool printing = m_doc.printsOnPaper();
        onPaper->setChecked(printing);
        paper->setVisible(printing);
        paper->setCurrent(QString::fromStdString(r.printStock));
        paperDescription->setText(stockDescription(r.printStock));
        paperDescription->setVisible(!paperDescription->text().isEmpty());
        // offered only while the paper does not suit the film: a paper of the
        // reference's kind (and section) is one of several right ones
        bool suggest = false;
        if (printing && f && !f->targetPrint.empty() && f->targetPrint != r.printStock) {
            const auto &papers = m_doc.packs().paperEntries();
            for (const PackIndexEntry &e : papers)
                suggest = suggest || e.stock == f->targetPrint;
            suggest = suggest && !paperSuits(papers, f->targetPrint, r.printStock);
        }
        reference->setVisible(suggest);
    });
}

// MARK: - Exposure

void Inspector::buildExposure()
{
    auto *section = new Section(QStringLiteral("Negative Exposure"), QStringLiteral("How much light the film received."));
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();

    auto *autoExposure = new ToggleRow(QStringLiteral("Auto exposure"));
    autoExposure->setHelp(QStringLiteral(
        "Meters the frame and sets the Exposure slider to it: the median is pulled most of the way to an 18% grey, "
        "but never so far that the brightest tones run past the stock's highlight headroom. Move the slider to take "
        "over from there; that turns the auto off."));
    // turning an auto off by hand keeps the slider where the meter had it
    connect(autoExposure, &ToggleRow::toggled, this, [this](bool on) {
        edit([&](Recipe &r) {
            if (!on && r.autoExposure && m_doc.metered().exposureEV)
                r.exposureEV = *m_doc.metered().exposureEV;
            r.autoExposure = on;
        });
    });
    body->addWidget(autoExposure);

    auto *exposure = new ParamSlider(QStringLiteral("Exposure"), -5, 5, 0, 2, QStringLiteral(" EV"));
    exposure->setHelp(QStringLiteral("Moves the scene along the film's characteristic curve. Overexposing a colour "
                                     "negative lifts shadow detail and desaturates; underexposing crushes it."));
    // moving a metered slider stores the value and turns the auto off
    connect(exposure, &ParamSlider::valueChanged, this, [this](double v) {
        edit([&](Recipe &r) {
            r.exposureEV = v;
            r.autoExposure = false;
        });
    });
    body->addWidget(exposure);

    auto *filter = new Choice(QStringLiteral("Filter"));
    connect(filter, &Choice::chosen, this, [this](const QVariant &v) {
        edit([&](Recipe &r) {
            if (v.toString().isEmpty())
                r.lensFilter.reset();
            else
                r.lensFilter = v.toString().toStdString();
        });
    });
    body->addWidget(filter);

    auto *wb = new Choice(QStringLiteral("White balance"));
    for (WhiteBalance w : kWhiteBalances)
        wb->addItem(whiteBalanceLabel(w), int(w));
    wb->setHelp(QStringLiteral("The RAW is decoded for this illuminant, so the film sees the light the way it would "
                               "have on set. Film reference uses whatever the loaded stock is balanced for."));
    connect(wb, &Choice::chosen, this, [this](const QVariant &v) { m_doc.setWhiteBalance(WhiteBalance(v.toInt())); });
    body->addWidget(wb);

    auto *summary = new QLabel;
    summary->setFont(theme::panelMono(10));
    body->addWidget(summary);

    auto *temperature = new ParamSlider(QStringLiteral("Temperature"), 2000, 12000, 5500, 0, QStringLiteral(" K"));
    connect(temperature, &ParamSlider::valueChanged, this, [this](double v) { m_doc.setCustomTemperature(v); });
    body->addWidget(temperature);
    auto *tintSlider = new ParamSlider(QStringLiteral("Tint"), -150, 150, 0, 0);
    connect(tintSlider, &ParamSlider::valueChanged, this, [this](double v) { m_doc.setCustomTint(v); });
    body->addWidget(tintSlider);

    auto *reset = new LinkButton(QStringLiteral("Reset exposure"));
    connect(reset, &QPushButton::clicked, this, [this] { m_doc.resetExposure(); });
    body->addWidget(reset);

    QString filtersOf;
    m_refreshers.push_back([=, this]() mutable {
        const Recipe &r = m_doc.recipe();
        const ProfilePack *film = m_doc.filmPack();
        section->setTitle(film && film->isPositive() ? QStringLiteral("Exposure") : QStringLiteral("Negative Exposure"));
        autoExposure->setChecked(r.autoExposure);
        exposure->setValue(r.autoExposure && m_doc.metered().exposureEV ? *m_doc.metered().exposureEV : r.exposureEV);

        const bool filters = film && !film->lensFilters.empty();
        filter->setVisible(filters);
        if (filters && filtersOf != QString::fromStdString(film->stock)) {
            filtersOf = QString::fromStdString(film->stock);
            filter->clear();
            filter->addItem(QStringLiteral("None"), QString());
            bool wratten = false;
            for (const LensFilterRef &f : film->lensFilters) {
                filter->addItem(QString::fromStdString(f.designation()) + QStringLiteral(" · ") + filterFactor(f.factor),
                                QString::fromStdString(f.id));
                wratten = wratten || !f.wratten.empty();
            }
            filter->setHelp(wratten
                ? QStringLiteral("A coloured filter on the lens, measured from Kodak's Wratten data. It passes its own "
                                 "colour and holds back the rest: yellow, orange and red darken a blue sky "
                                 "progressively; red lightens skin and darkens foliage; green does the opposite; blue "
                                 "lightens skies and haze and deepens reds. Exposure is opened up by the filter "
                                 "factor shown, as a photographer would, so a grey card prints the same.")
                : QStringLiteral("A warming, cooling or conversion filter on the lens, measured from its maker's "
                                 "transmission curves (Kodak's Wratten 81C, 82A, 82C, 85 and 85B, Tiffen's 812): the "
                                 "film sees the scene through it, wavelength by wavelength, with its own "
                                 "sensitivities. The 81C holds back blue and some green, a plain amber warmth; the "
                                 "812 holds back violet and a little blue and lets blue and green through alike, so "
                                 "its warmth leans pink: both for daylight film's cool shade, overcast light and "
                                 "flash. The 82A and 82C hold back red and some green, the 82C about twice as much: "
                                 "they cool warm light, morning and evening sun on daylight film, or lamps warmer "
                                 "than a tungsten film's 3200 K, the 82A taking 3000 K and the 82C 2800 K to about "
                                 "3200 K. The 85 and 85B hold back "
                                 "blue and much of the green and pass the red: they convert daylight for tungsten "
                                 "film, rated 5500 K to 3400 K and to 3200 K. Measured, both go further than rated, "
                                 "to about 3300 K and 2800 K, and a tungsten film's own layers see the same: balanced "
                                 "for 3200 K, it takes daylight through the 85 a little cool and through the 85B a "
                                 "little warm. Kodak names the 85 for its tungsten stocks in daylight. On daylight "
                                 "film they warm strongly. Exposure is opened up by the filter factor shown, as a "
                                 "photographer would, so the picture keeps its brightness: for the 85 and 85B the "
                                 "factor in daylight, the light they are made for."));
        }
        if (filters)
            filter->setCurrent(r.lensFilter ? QString::fromStdString(*r.lensFilter) : QString());

        wb->setCurrent(int(m_doc.whiteBalance()));
        summary->setText(m_doc.whiteBalanceSummary());
        QPalette p = summary->palette();
        p.setColor(QPalette::WindowText, m_doc.isBusy() && m_doc.isDecoding() ? QColor(255, 159, 10) : theme::tertiary());
        summary->setPalette(p);
        const bool custom = m_doc.whiteBalance() == WhiteBalance::Custom;
        temperature->setVisible(custom);
        tintSlider->setVisible(custom);
        temperature->setValue(m_doc.customTemperature());
        tintSlider->setValue(m_doc.customTint());
    });
}

// MARK: - Graduated Exposure

// Capture, not darkroom: the gradients change what the film receives, which is
// why they sit with the exposure and not with Dodge & Burn.
void Inspector::buildGradients()
{
    auto *section = new Section(QStringLiteral("Graduated Exposure"),
                                QStringLiteral("Exposure compensation that fades across the frame, given to the film "
                                               "when the picture is taken."));
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();
    auto *empty = note(QStringLiteral(
        "Add a gradient or an oval, then drag its handles on the image: the full compensation is at the solid line, "
        "none past the dashed one. A gradient's middle handle moves it, as an oval's centre does. They stack, each "
        "adding its own exposure where it covers."));
    body->addWidget(empty);
    auto *rows = new QWidget;
    auto *rowsLayout = new QVBoxLayout(rows);
    rowsLayout->setContentsMargins(0, theme::px(0), 0, 0);
    rowsLayout->setSpacing(theme::px(2));
    body->addWidget(rows);
    auto *add = new QWidget;
    auto *addRow = new QHBoxLayout(add);
    addRow->setContentsMargins(0, theme::px(4), 0, 0);
    addRow->setSpacing(theme::px(6));
    auto *addLinear = addButton(QStringLiteral("Add gradient"), icons::Icon::Gradient);
    connect(addLinear, &QPushButton::clicked, this, [this] { m_doc.addGradient(false); });
    auto *addOval = addButton(QStringLiteral("Add oval"), icons::Icon::Oval);
    connect(addOval, &QPushButton::clicked, this, [this] { m_doc.addGradient(true); });
    addRow->addWidget(addLinear);
    addRow->addWidget(addOval);
    addRow->addStretch(1);
    auto *gradientLines = linesButton(m_doc, this, m_refreshers);
    addRow->addWidget(gradientLines);
    body->addWidget(add);

    // the rows, built again when the gradients or the selection change
    auto built = std::make_shared<QString>();
    auto rowRefreshers = std::make_shared<std::vector<std::function<void()>>>();
    m_refreshers.push_back([=, this] {
        const Recipe &r = m_doc.recipe();
        empty->setVisible(r.gradients.empty());
        const bool more = int(r.gradients.size()) < kMaxExposureGradients;
        addLinear->setVisible(more);
        addOval->setVisible(more);
        gradientLines->setVisible(!r.gradients.empty());
        QString signature = QString::fromStdString(m_doc.selected());
        for (const ExposureGradient &g : r.gradients)
            signature += QLatin1Char('|') + QString::fromStdString(g.id);
        if (signature != *built) {
            *built = signature;
            rowRefreshers->clear();
            while (QLayoutItem *item = rowsLayout->takeAt(0)) {
                delete item->widget();
                delete item;
            }
            for (const ExposureGradient &g : r.gradients) {
                const std::string id = g.id;
                const bool selected = id == m_doc.selected();
                auto *row = new ItemRow(selected, [this, id] { m_doc.setSelected(id); });
                auto *head = new QHBoxLayout;
                head->setSpacing(theme::px(5));
                auto *enabled = new QCheckBox;
                auto *name = new QLabel(QString::fromStdString(g.name));
                QFont f = theme::panelLabel();
                f.setWeight(selected ? QFont::DemiBold : QFont::Normal);
                name->setFont(f);
                auto *ev = new QLabel;
                ev->setFont(theme::panelMono(10));
                QPalette p = ev->palette();
                p.setColor(QPalette::WindowText, theme::tertiary());
                ev->setPalette(p);
                auto *remove = deleteButton(QStringLiteral("Delete this gradient."));
                head->addWidget(enabled);
                head->addWidget(name);
                head->addStretch(1);
                head->addWidget(ev);
                head->addWidget(remove);
                row->layout()->addLayout(head);
                auto edit = [this, id](const std::function<void(ExposureGradient &)> &change) {
                    Recipe r = m_doc.recipe();
                    for (ExposureGradient &x : r.gradients)
                        if (x.id == id)
                            change(x);
                    m_doc.setRecipe(r);
                };
                connect(enabled, &QCheckBox::toggled, this, [edit](bool on) { edit([&](ExposureGradient &x) { x.enabled = on; }); });
                connect(remove, &QToolButton::clicked, this, [this, id] { m_doc.removeGradient(id); });
                ParamSlider *exposure = nullptr, *feather = nullptr;
                QCheckBox *invert = nullptr;
                if (selected) {
                    exposure = new ParamSlider(QStringLiteral("Exposure"), -4, 4, 0, 2, QStringLiteral(" EV"));
                    exposure->setHelp(QStringLiteral(
                        "Exposure on the covered side, like the Exposure slider: positive gives the film more light, "
                        "negative less. Where gradients overlap, their exposures add."));
                    connect(exposure, &ParamSlider::valueChanged, this,
                            [edit](double v) { edit([&](ExposureGradient &x) { x.exposureEV = v; }); });
                    row->layout()->addWidget(exposure);
                    if (g.isOval()) {
                        feather = new ParamSlider(QStringLiteral("Feather"), 0, 1, ExposureGradient::kDefaultFeather, 2);
                        feather->setHelp(QStringLiteral(
                            "How gradually the compensation fades: full inside the oval shrunk by this share of its "
                            "size (the solid line), none outside the oval (the dashed one). 0 is a hard edge."));
                        connect(feather, &ParamSlider::valueChanged, this,
                                [edit](double v) { edit([&](ExposureGradient &x) { x.feather = v; }); });
                        invert = new QCheckBox(QStringLiteral("Invert"));
                        invert->setFont(theme::panelSmall());
                        invert->setToolTip(QStringLiteral("The compensation outside the oval instead of inside it."));
                        connect(invert, &QCheckBox::toggled, this, [edit](bool on) {
                            edit([&](ExposureGradient &x) { x.inverted = on ? std::optional<bool>(true) : std::nullopt; });
                        });
                        row->layout()->addWidget(feather);
                        row->layout()->addWidget(invert);
                    }
                }
                rowsLayout->addWidget(row);
                // shown now: one added while its section is on screen was not
                row->show();
                rowRefreshers->push_back([this, id, row, enabled, ev, exposure, feather, invert] {
                    for (const ExposureGradient &x : m_doc.recipe().gradients) {
                        if (x.id != id)
                            continue;
                        const QSignalBlocker block(enabled);
                        enabled->setChecked(x.enabled);
                        const QString text = QStringLiteral("%1%2 EV")
                                                 .arg(x.exposureEV >= 0 ? "+" : "")
                                                 .arg(x.exposureEV + 0.0, 0, 'f', 2);
                        if (text != ev->text()) {
                            ev->setText(text);
                            row->layout()->invalidate();
                            row->layout()->activate();
                        }
                        if (exposure)
                            exposure->setValue(x.exposureEV);
                        if (feather)
                            feather->setValue(x.featherAmount());
                        if (invert) {
                            const QSignalBlocker blockInvert(invert);
                            invert->setChecked(x.isInverted());
                        }
                    }
                });
            }
        }
        for (const auto &refresh : *rowRefreshers)
            refresh();
    });
}

// MARK: - The Print

void Inspector::buildPrint()
{
    auto *section = new Section(QStringLiteral("The Print"),
                                QStringLiteral("How bright the print is, how much contrast it carries, and the curves "
                                               "laid on it last."));
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();

    // the finished print's histogram, and the curves laid on it last; they
    // follow every frame
    auto *histogram = new HistogramView;
    body->addWidget(histogram);
    body->addSpacing(theme::px(6));
    auto *curves = new CurvesEditor;
    body->addWidget(curves);
    body->addSpacing(theme::px(6));
    connect(curves, &CurvesEditor::curvesChanged, this, [this](const std::optional<PrintCurves> &c) {
        edit([&](Recipe &r) { r.curves = c; });
    });
    connect(&m_doc, &Document::imageChanged, this, [this, histogram, curves] {
        histogram->setBins(m_doc.histogram().after);
        curves->setHistogram(m_doc.histogram());
    });

    auto *autoBrightness = new ToggleRow(QStringLiteral("Auto brightness"));
    autoBrightness->setHelp(QStringLiteral(
        "Meters the textured parts of the frame and sets Brightness to move the midtones partway toward a mid-grey "
        "print, so a deliberately low-key or high-key shot keeps its mood. Move the slider to take over from there; "
        "that turns the auto off."));
    connect(autoBrightness, &ToggleRow::toggled, this, [this](bool on) {
        edit([&](Recipe &r) {
            if (!on && r.autoDensity && m_doc.metered().brightness)
                r.brightness = *m_doc.metered().brightness;
            r.autoDensity = on;
        });
    });
    body->addWidget(autoBrightness);
    body->addWidget(specSlider(
        [] { return controls::brightness; },
        [this] {
            const Recipe &r = m_doc.recipe();
            return r.autoDensity && m_doc.metered().brightness ? *m_doc.metered().brightness : r.brightness;
        },
        [this](double v) {
            edit([&](Recipe &r) {
                r.brightness = v;
                r.autoDensity = false;
            });
        }));
    body->addWidget(specSlider([] { return controls::printExposure; }, [this] { return m_doc.recipe().density; },
                               [this](double v) { edit([&](Recipe &r) { r.density = v; }); }));

    auto *autoContrast = new ToggleRow(QStringLiteral("Auto contrast"));
    autoContrast->setHelp(QStringLiteral(
        "Fits the frame's textured range onto the paper and sets Contrast to it: softens until the darkest and "
        "lightest textured tones still hold detail, and hardens a flat scene only partway. Move the slider to take "
        "over from there; that turns the auto off."));
    connect(autoContrast, &ToggleRow::toggled, this, [this](bool on) {
        edit([&](Recipe &r) {
            if (!on && r.autoGrade && m_doc.metered().grade)
                r.grade = *m_doc.metered().grade;
            r.autoGrade = on;
        });
    });
    body->addWidget(autoContrast);
    body->addWidget(specSlider(
        [this] {
            const ProfilePack *film = m_doc.filmPack();
            return controls::contrast(film ? film->softestGrade() : kGradeMax);
        },
        [this] {
            const Recipe &r = m_doc.recipe();
            return r.autoGrade && m_doc.metered().grade ? *m_doc.metered().grade : r.grade;
        },
        [this](double v) {
            edit([&](Recipe &r) {
                r.grade = v;
                r.autoGrade = false;
            });
        },
        [this] { return m_doc.defaultGrade(); }));

    auto *split = note({});
    QFont f = theme::panelSmall();
    f.setWeight(QFont::Medium);
    split->setFont(f);
    body->addWidget(split);
    body->addWidget(specSlider([] { return controls::shadowContrast; }, [this] { return m_doc.recipe().shadowGrade; },
                               [this](double v) { edit([&](Recipe &r) { r.shadowGrade = v; }); }));
    body->addWidget(specSlider([] { return controls::highlightContrast; },
                               [this] { return m_doc.recipe().highlightGrade; },
                               [this](double v) { edit([&](Recipe &r) { r.highlightGrade = v; }); }));

    m_refreshers.push_back([=, this] {
        const Recipe &r = m_doc.recipe();
        autoBrightness->setChecked(r.autoDensity);
        autoContrast->setChecked(r.autoGrade);
        split->setText(m_vocabulary == Vocabulary::Photographic ? QStringLiteral("Split contrast")
                                                                : QStringLiteral("Split grade"));
        curves->setCurves(r.curves);
    });
}

// MARK: - Shadows & Highlights

void Inspector::buildShadowsHighlights()
{
    auto *section = new Section(
        QStringLiteral("Shadows & Highlights"),
        QStringLiteral("Lighten or darken one half of the print without touching mid-grey, then set how each end "
                       "rolls off."));
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();
    auto recipeValue = [this](double Recipe::*v) { return [this, v] { return m_doc.recipe().*v; }; };
    auto setRecipe = [this](double Recipe::*v) { return [this, v](double x) { edit([&](Recipe &r) { r.*v = x; }); }; };

    body->addWidget(specSlider([] { return controls::shadows; }, recipeValue(&Recipe::shadows), setRecipe(&Recipe::shadows)));
    body->addWidget(specSlider([] { return controls::highlights; }, recipeValue(&Recipe::highlights),
                               setRecipe(&Recipe::highlights)));
    body->addWidget(hairline());
    body->addWidget(specSlider([] { return controls::blacks; }, recipeValue(&Recipe::toe), setRecipe(&Recipe::toe)));
    body->addWidget(specSlider([] { return controls::blacksRange; }, recipeValue(&Recipe::toeWidth),
                               setRecipe(&Recipe::toeWidth), [] { return 1.0; }));
    body->addWidget(specSlider([] { return controls::whites; }, recipeValue(&Recipe::shoulder), setRecipe(&Recipe::shoulder)));
    body->addWidget(specSlider([] { return controls::whitesRange; }, recipeValue(&Recipe::shoulderWidth),
                               setRecipe(&Recipe::shoulderWidth), [] { return 1.0; }));
    body->addWidget(specSlider([] { return controls::midtoneContrast; }, recipeValue(&Recipe::snap),
                               setRecipe(&Recipe::snap)));

    auto *crossover = new Disclosure(QStringLiteral("Colour crossover"));
    crossover->body()->addWidget(note(QStringLiteral(
        "Each dye layer has its own curve. A filter can only shift a whole layer in parallel, so it cannot fix "
        "crossover: shadows casting one colour and highlights the complement. These can.")));
    const QStringList rgb{QStringLiteral("R"), QStringLiteral("G"), QStringLiteral("B")};
    const QList<QColor> rgbTints{tint(255, 69, 58), tint(48, 209, 88), tint(10, 132, 255)};
    struct Trim {
        RGBTrim Recipe::*value;
        double range;
        QString photographic, darkroom;
    };
    const Trim trims[] = {{&Recipe::gradeTrim, 30, QStringLiteral("Contrast"), QStringLiteral("Grade trim")},
                          {&Recipe::toeTrim, 1, QStringLiteral("Blacks"), QStringLiteral("Toe trim")},
                          {&Recipe::shoulderTrim, 1, QStringLiteral("Whites"), QStringLiteral("Shoulder trim")},
                          {&Recipe::snapTrim, 0.5, QStringLiteral("Midtones"), QStringLiteral("Snap trim")}};
    for (const Trim &t : trims) {
        auto *row = new TrimRow(t.photographic, rgb, rgbTints, -t.range, t.range);
        connect(row, &TrimRow::valueChanged, this, [this, value = t.value](int i, double v) {
            edit([&](Recipe &r) {
                RGBTrim &trim = r.*value;
                (i == 0 ? trim.red : i == 1 ? trim.green : trim.blue) = v;
            });
        });
        crossover->body()->addWidget(row);
        m_refreshers.push_back([=, this] {
            const RGBTrim &trim = m_doc.recipe().*(t.value);
            row->setTitle(m_vocabulary == Vocabulary::Photographic ? t.photographic : t.darkroom);
            row->setValues(trim.red, trim.green, trim.blue);
        });
    }
    body->addWidget(crossover);

    auto *reset = new LinkButton(QStringLiteral("Reset tone"));
    connect(reset, &QPushButton::clicked, this, [this] { m_doc.resetTone(); });
    body->addWidget(reset);
    m_refreshers.push_back([=, this] { crossover->setVisible(!m_doc.printsInSilver()); });
}

// MARK: - Colour

void Inspector::buildColour()
{
    auto *section = new Section(QStringLiteral("Colour"));
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();

    auto *temperature = specSlider([] { return controls::temperature; }, [this] { return m_doc.recipe().filterShiftY; },
                                   [this](double v) { edit([&](Recipe &r) { r.filterShiftY = v; }); });
    auto *tintSlider = specSlider([] { return controls::tint; }, [this] { return m_doc.recipe().filterShiftM; },
                                  [this](double v) { edit([&](Recipe &r) { r.filterShiftM = v; }); });
    body->addWidget(temperature);
    body->addWidget(tintSlider);

    const QStringList cmy{QStringLiteral("C"), QStringLiteral("M"), QStringLiteral("Y")};
    const QList<QColor> cmyTints{tint(50, 173, 230), tint(255, 51, 179), tint(255, 214, 10)};
    std::vector<TrimRow *> regional;
    for (const auto &[title, value, help] :
         {std::tuple{QStringLiteral("Shadow colour"), &Recipe::shadowCMY,
                     QStringLiteral("Colour correction weighted to the shadows only, in Kodak CC units.")},
          std::tuple{QStringLiteral("Highlight colour"), &Recipe::highlightCMY,
                     QStringLiteral("Colour correction weighted to the highlights only, in Kodak CC units.")}}) {
        auto *row = new TrimRow(title, cmy, cmyTints, -20, 20);
        row->setHelp(help);
        connect(row, &TrimRow::valueChanged, this, [this, value](int i, double v) {
            edit([&](Recipe &r) {
                CMYOffset &o = r.*value;
                (i == 0 ? o.cyan : i == 1 ? o.magenta : o.yellow) = v;
            });
        });
        body->addWidget(row);
        regional.push_back(row);
        m_refreshers.push_back([this, row, value] {
            const CMYOffset &o = m_doc.recipe().*value;
            row->setValues(o.cyan, o.magenta, o.yellow);
        });
    }
    body->addWidget(specSlider([] { return controls::highlightProtection; },
                               [this] { return m_doc.recipe().preflashExposure; },
                               [this](double v) { edit([&](Recipe &r) { r.preflashExposure = v; }); }));

    auto *reset = new LinkButton(QStringLiteral("Reset colour"));
    connect(reset, &QPushButton::clicked, this, [this] { m_doc.resetColour(); });
    body->addWidget(reset);

    m_refreshers.push_back([=, this] {
        const bool silver = m_doc.printsInSilver();
        section->setSubtitle(silver ? QStringLiteral("A black-and-white paper prints in silver, which has no colour to "
                                                     "balance. Pre-flash still holds the highlights.")
                                    : QStringLiteral("Overall balance moves the enlarger's real filters. The regional "
                                                     "pair works in density, which a filter cannot do."));
        temperature->setVisible(!silver);
        tintSlider->setVisible(!silver);
        for (TrimRow *row : regional)
            row->setVisible(!silver);
    });
}

// MARK: - Focus masks

// The list under the sharp area's controls: areas with their own share of the
// lens's blur (FocusField.h), added, chosen and deleted as Dodge & Burn's
// masks are, and drawn on the picture with the same handles.
// The brush of the selected brush mask: painting on or off, its size, Find
// object, and what the object model is doing.
std::function<void()> Inspector::brushControls(QLayout *layout, const std::string &id)
{
    auto *paint = new QCheckBox(QStringLiteral("Paint on the picture"));
    paint->setFont(theme::panelSmall());
    paint->setToolTip(QStringLiteral(
        "**When on**, a drag on the picture paints a stroke into this mask.\n"
        "- Alt while dragging takes paint away.\n"
        "- Ctrl + wheel sizes the brush.\n"
        "- Escape or Return puts the brush down.\n\n"
        "**When off**, the brush is put down and the picture can be clicked and dragged as usual."));
    connect(paint, &QCheckBox::toggled, this, [this](bool on) { m_doc.setBrushing(on); });
    layout->addWidget(paint);
    auto *size = new ParamSlider(QStringLiteral("Brush size"), 0.2, 30, 3, 1, QStringLiteral("%"));
    size->setSubItem(true);
    size->setExponent(2);
    size->setHelp(QStringLiteral(
        "Sets the brush's radius, in % of the frame's short side. A stroke keeps the size it was painted with."));
    connect(size, &ParamSlider::valueChanged, this, [this](double v) { m_doc.setBrushSize(v / 100); });
    layout->addWidget(size);
    auto *autoMask = new QCheckBox(QStringLiteral("Auto Mask"));
    autoMask->setFont(theme::panelSmall());
    autoMask->setToolTip(QStringLiteral(
        "**When on**, a stroke covers only what is close in colour to the point under the brush's centre and is "
        "connected to it, so it stops at edges.\n\n"
        "**When off**, a stroke covers everything the brush went over.\n\n"
        "Turning it on turns Find object off."));
    connect(autoMask, &QCheckBox::toggled, this, [this](bool on) { m_doc.setBrushAutoMask(on); });
    layout->addWidget(autoMask);
    auto *find = new QCheckBox(QStringLiteral("Find object"));
    find->setFont(theme::panelSmall());
    find->setToolTip(QStringLiteral(
        "**When on**, each stroke covers the object it was drawn over, as the object model (SAM 2.1) finds it, with the "
        "object's own edge, so paint roughly over the whole object.\n\n"
        "**When off**, a stroke covers what the brush went over, freehand.\n\n"
        "Turning it on turns Auto Mask off. Strokes keep how they were painted."));
    connect(find, &QCheckBox::toggled, this, [this](bool on) { m_doc.setBrushFindsObject(on); });
    layout->addWidget(find);
    auto *status = note(QString());
    status->setWordWrap(true);
    layout->addWidget(status);
    // Without the object model Find object has nothing to ask: its download
    // is offered here (the installer's optional step fetches the same).
    auto *modelGet = new LinkButton(QStringLiteral("Download the object model (805 MB)"));
    layout->addWidget(modelGet);
    auto *modelStop = new LinkButton(QStringLiteral("Stop the download"));
    layout->addWidget(modelStop);
    connect(modelGet, &QPushButton::clicked, this, [] { ModelDownload::objectModel().start(); });
    connect(modelStop, &QPushButton::clicked, this, [] { ModelDownload::objectModel().cancel(); });
    connect(&ModelDownload::objectModel(), &ModelDownload::changed, this, &Inspector::refresh, Qt::UniqueConnection);
    auto *clear = new QPushButton(QStringLiteral("Clear strokes"));
    clear->setFont(theme::panelSmall());
    clear->setToolTip(QStringLiteral("Takes every stroke out of this mask. The mask itself stays."));
    connect(clear, &QPushButton::clicked, this, [this, id] {
        Recipe r = m_doc.recipe();
        for (FocusMask &x : r.lens.masks)
            if (x.id == id)
                x.strokes.clear();
        m_doc.setRecipe(r);
    });
    layout->addWidget(clear);
    return [this, paint, size, autoMask, find, status, modelGet, modelStop, clear, id] {
        bool there = false;
        size_t strokes = 0;
        for (const FocusMask &x : m_doc.recipe().lens.masks)
            if (x.id == id) {
                there = true;
                strokes = x.strokes.size();
            }
        if (!there)
            return;
        {
            const QSignalBlocker a(paint), b(find), c(autoMask);
            paint->setChecked(m_doc.brushing());
            autoMask->setChecked(m_doc.brushAutoMask());
            find->setChecked(m_doc.brushFindsObject());
        }
        size->setValue(m_doc.brushSize() * 100);
        clear->setEnabled(strokes > 0);
        QString text;
        const ModelDownload &download = ModelDownload::objectModel();
        // no flx-depth beside the app: a build without it, which cannot use the model either
        const bool offer = m_doc.brushFindsObject() && QFileInfo(depthRunnerFile()).isFile()
                           && !Document::objectsCanBeFound();
        if (offer && download.unpacking())
            text = QStringLiteral("Unpacking the object model…");
        else if (offer && download.active())
            text = download.fraction() >= 0
                ? QStringLiteral("Downloading the object model, %1% of %2 MB. An interrupted download resumes where it "
                    "stopped.")
                      .arg(qRound(download.fraction() * 100))
                      .arg(qRound(double(download.totalBytes()) / (1024.0 * 1024)))
                : QStringLiteral("Downloading the object model.");
        else if (offer)
            text = (download.error().isEmpty() ? QString() : capitalised(download.error()) + QStringLiteral(". "))
                   + QStringLiteral("Find object needs the object model (SAM 2.1 Hiera large by Meta, Apache 2.0 "
                       "licence). It is downloaded once (805 MB) from huggingface.co and runs on this computer's "
                       "graphics card, so no picture leaves the computer. Until then a stroke covers what "
                                    "the brush went over.");
        else if (m_doc.objectBeingFound())
            text = QStringLiteral("Finding the object…");
        else if (!m_doc.objectError().isEmpty())
            text = QStringLiteral("No object was found because ") + m_doc.objectError() + QLatin1Char('.');
        status->setText(text);
        status->setVisible(!text.isEmpty());
        modelGet->setVisible(offer && !download.active());
        modelStop->setVisible(offer && download.active() && !download.unpacking());
    };
}

namespace {

// 8-bit sRGB of a CIELAB (D65) colour, for a picked range colour's swatch.
QColor fromLab(double l, double a, double b)
{
    const double fy = (l + 16) / 116, fx = fy + a / 500, fz = fy - b / 200;
    const auto inverse = [](double t) { return t > 6.0 / 29 ? t * t * t : 3 * (6.0 / 29) * (6.0 / 29) * (t - 4.0 / 29); };
    const double x = 0.95047 * inverse(fx), y = inverse(fy), z = 1.08883 * inverse(fz);
    const double lin[3] = {3.2406 * x - 1.5372 * y - 0.4986 * z, -0.9689 * x + 1.8758 * y + 0.0415 * z,
                           0.0557 * x - 0.2040 * y + 1.0570 * z};
    int c[3];
    for (int i = 0; i < 3; ++i) {
        const double v = std::clamp(lin[i], 0.0, 1.0);
        c[i] = int(std::lround(255 * (v <= 0.0031308 ? 12.92 * v : 1.055 * std::pow(v, 1 / 2.4) - 0.055)));
    }
    return QColor(c[0], c[1], c[2]);
}

} // namespace

std::function<void()> Inspector::rangeControls(QLayout *layout, const std::string &id)
{
    auto change = [this, id](const std::function<void(FocusMask &)> &with) {
        Recipe r = m_doc.recipe();
        for (FocusMask &x : r.lens.masks)
            if (x.id == id)
                with(x);
        m_doc.setRecipe(r);
    };
    auto *rangeRow = new QHBoxLayout;
    rangeRow->setSpacing(theme::px(6));
    auto *rangeLabel = new QLabel(QStringLiteral("Range"));
    rangeLabel->setFont(theme::panelSmall());
    auto *range = new QComboBox;
    range->setFont(theme::panelSmall());
    range->addItems({QStringLiteral("Off"), QStringLiteral("Colour"), QStringLiteral("Lightness"),
                     QStringLiteral("Colour and lightness")});
    range->setToolTip(QStringLiteral(
        "Limits the mask to parts of the picture by colour, by lightness, or by both. For example, an oval over a "
        "flower with Colour set on its petals leaves out the leaves between them."));
    rangeRow->addWidget(rangeLabel);
    rangeRow->addWidget(range, 1);
    if (auto *box = qobject_cast<QBoxLayout *>(layout))
        box->addLayout(rangeRow);
    connect(range, &QComboBox::currentIndexChanged, this, [this, change](int i) {
        change([&](FocusMask &x) {
            x.rangeColour = i == 1 || i == 3;
            x.rangeLuminance = i == 2 || i == 3;
        });
        // a colour range without a colour yet: the next click picks one
        if ((i == 1 || i == 3) && !m_doc.rangePicking()) {
            bool none = true;
            for (const FocusMask &x : m_doc.recipe().lens.masks)
                if (x.id == m_doc.selected())
                    none = x.rangeColours.empty();
            if (none)
                m_doc.setRangePicking(true);
        }
        if (i == 0 || i == 2)
            m_doc.setRangePicking(false);
    });
    auto *pick = new QCheckBox(QStringLiteral("Pick colours on the picture"));
    pick->setFont(theme::panelSmall());
    pick->setToolTip(QStringLiteral(
        "While on, a click on the picture sets the colour the mask keeps.\n\n"
        "- Shift + click adds a colour (up to 5).\n"
        "- Alt + click on a colour's ring takes it out.\n"
        "- Escape or Return ends picking.\n\n"
        "Painting with the brush is paused meanwhile."));
    connect(pick, &QCheckBox::toggled, this, [this](bool on) { m_doc.setRangePicking(on); });
    layout->addWidget(pick);
    auto *swatches = new QLabel;
    swatches->setFont(theme::panelSmall());
    swatches->setTextFormat(Qt::RichText);
    swatches->setWordWrap(true);
    layout->addWidget(swatches);
    auto *clearColours = new LinkButton(QStringLiteral("Clear colours"));
    clearColours->setToolTip(QStringLiteral("Takes all picked colours out. Alt + click on a colour's ring on the "
                                            "picture takes out that one alone."));
    connect(clearColours, &QPushButton::clicked, this, [this] { m_doc.removeRangeColour(-1); });
    layout->addWidget(clearColours);
    auto *amount = new ParamSlider(QStringLiteral("Colour range"), 0, 100, 50, 0);
    amount->setSubItem(true);
    amount->setHelp(QStringLiteral(
        "Sets how much a colour may differ from the picked colours and still count.\n\n"
        "Lower values keep only nearly the same colour. Higher values also keep similar hues and shades.\n\n"
        "Differences in lightness count half, so shaded parts of the same colour stay in."));
    connect(amount, &ParamSlider::valueChanged, this, [this, change](double v) {
        change([&](FocusMask &x) { x.rangeAmount = v; });
        m_doc.pulseFocusMaskTint();
    });
    connect(amount, &ParamSlider::pressedChanged, this, [doc = &m_doc](bool on) { doc->holdFocusMaskTint(on); });
    layout->addWidget(amount);
    // `flipped`: the slider shows 100 - the value (Toe: 100 % reaches black)
    auto lightness = [&](const QString &title, double initial, double top, const QString &help, double FocusMask::*member,
                         bool flipped = false) {
        auto *s = new ParamSlider(title, 0, top, initial, 0, QStringLiteral("%"));
        s->setSubItem(true);
        s->setHelp(help);
        connect(s, &ParamSlider::valueChanged, this, [this, change, member, flipped](double v) {
            change([&](FocusMask &x) { x.*member = flipped ? 100 - v : v; });
            m_doc.pulseFocusMaskTint();
        });
        connect(s, &ParamSlider::pressedChanged, this, [doc = &m_doc](bool on) { doc->holdFocusMaskTint(on); });
        layout->addWidget(s);
        return s;
    };
    auto *low = lightness(QStringLiteral("Toe"), 100, 100,
                          QStringLiteral("Sets how far into the dark end of the histogram the mask reaches.\n\n"
                              "At 100% it reaches down to black. Lower values drop the darkest parts, and at 0% only "
                              "white is left."),
                          &FocusMask::rangeLow, true);
    auto *high = lightness(QStringLiteral("Shoulder"), 100, 100,
                           QStringLiteral("Sets how far into the light end of the histogram the mask reaches.\n\n"
                               "At 100% it reaches up to white. Lower values drop the lightest parts, and at 0% only "
                               "black is left.\n\n"
                               "With Toe and Shoulder both at 100% the mask covers the whole histogram."),
                           &FocusMask::rangeHigh);
    auto *smooth = lightness(QStringLiteral("Smoothness"), 10, 50,
                             QStringLiteral("Sets how far past either end the mask fades out, in lightness.\n\n"
                                 "Lower values give a hard cut between kept and dropped parts. Higher values give a "
                                 "gentle one."),
                             &FocusMask::rangeSmooth);
    return [this, id, rangeLabel, range, pick, swatches, clearColours, amount, low, high, smooth] {
        const FocusMask *m = nullptr;
        for (const FocusMask &x : m_doc.recipe().lens.masks)
            if (x.id == id)
                m = &x;
        if (!m)
            return;
        {
            const QSignalBlocker a(range), b(pick);
            range->setCurrentIndex(m->rangeColour ? (m->rangeLuminance ? 3 : 1) : m->rangeLuminance ? 2 : 0);
            pick->setChecked(m_doc.rangePicking());
        }
        QString text;
        for (const FocusRangeColour &c : m->rangeColours) {
            const QColor swatch = c.shown >= 0 ? QColor::fromRgb(QRgb(c.shown)) : fromLab(c.l, c.a, c.b);
            text += QStringLiteral("<span style=\"background-color:%1\">&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;&nbsp;</span>&nbsp;")
                        .arg(swatch.name());
        }
        if (m->rangeColours.empty())
            text = m_doc.rangePicking() ? QStringLiteral("Click on the picture to pick a colour.")
                                        : QStringLiteral("No colour is picked yet. Turn on Pick colours on the picture.");
        else if (m_doc.rangePicking())
            text += QStringLiteral("<br>Click replaces the colour, Shift + click adds one, and Alt + click on a ring "
                "removes it.");
        swatches->setText(text);
        pick->setVisible(m->rangeColour);
        swatches->setVisible(m->rangeColour);
        clearColours->setVisible(m->rangeColour && !m->rangeColours.empty());
        amount->setVisible(m->rangeColour);
        amount->setValue(m->rangeAmount);
        for (ParamSlider *s : {low, high, smooth})
            s->setVisible(m->rangeLuminance);
        low->setValue(100 - m->rangeLow);
        high->setValue(m->rangeHigh);
        smooth->setValue(m->rangeSmooth);
        (void)rangeLabel;
    };
}

void Inspector::buildFocusMasks(QVBoxLayout *body)
{
    auto *whole = new QWidget;
    auto *wholeLayout = new QVBoxLayout(whole);
    wholeLayout->setContentsMargins(0, theme::px(4), 0, 0);
    wholeLayout->setSpacing(theme::px(2));
    body->addWidget(whole);
    auto *heading = new QLabel(QStringLiteral("Focus masks"));
    heading->setFont(theme::panelLabel());
    heading->setToolTip(QStringLiteral(
        "Focus masks are areas that reduce (deblur) or increase (blur) the blur the focus shape gives.\n\n"
        "- They apply one after another in the order of the list.\n"
        "- Masks that overlap never count twice, so two that keep a place sharp leave it sharp, and two that blur it "
        "stop at the scene's own blur.\n"
        "- The lens draws one blur from the result.\n\n"
        "The selected mask's area is tinted on the picture, white where it deblurs and red where it blurs. Show focus "
        "map (F) shows what stays sharp."));
    wholeLayout->addWidget(heading);
    auto *empty = note(QStringLiteral("Add a mask to keep a part sharp that the focus shape does not reach, or to "
                                      "blur a part more than it does. Drag its points on the picture to place it."));
    wholeLayout->addWidget(empty);
    auto *rows = new QWidget;
    auto *rowsLayout = new QVBoxLayout(rows);
    rowsLayout->setContentsMargins(0, 0, 0, 0);
    rowsLayout->setSpacing(theme::px(2));
    wholeLayout->addWidget(rows);
    auto *tint = new QCheckBox(QStringLiteral("Tint masks while editing"));
    tint->setFont(theme::panelSmall());
    tint->setToolTip(QStringLiteral(
        "**When on**, a mask's area is tinted on the picture while its slider, line or point is held with the mouse, "
        "white where it deblurs and red where it blurs.\n\n"
        "**When off**, masks are never tinted.\n\n"
        "The setting applies to all focus masks and is kept between sessions."));
    connect(tint, &QCheckBox::toggled, this, [this](bool on) { m_doc.setFocusMaskTintShown(on); });
    // right under the heading, above the list: it is for all the masks
    auto *tintLine = new QWidget;
    auto *tintRow = new QHBoxLayout(tintLine);
    tintRow->setContentsMargins(0, 0, 0, 0);
    tintRow->setSpacing(theme::px(6));
    tintRow->addWidget(tint);
    tintRow->addStretch(1);
    auto *deblurColour = new QComboBox;
    deblurColour->setFont(theme::panelSmall());
    deblurColour->addItems({QStringLiteral("Deblur: auto"), QStringLiteral("Deblur: white"),
                            QStringLiteral("Deblur: black"), QStringLiteral("Deblur: colour…")});
    deblurColour->setToolTip(QStringLiteral(
        "Sets the colour of a deblurring mask's tint.\n\n"
        "- **Auto** uses white, or black where the area is mostly light.\n"
        "- The other choices are white, black, or a colour you choose.\n\n"
        "Blurring masks are always tinted red. The choice is kept between sessions."));
    connect(deblurColour, &QComboBox::activated, this, [this](int index) {
        QColor colour;
        if (index == 3) {
            colour = QColorDialog::getColor(m_doc.deblurTintColour(), this, QStringLiteral("Deblur tint"));
            if (!colour.isValid()) {
                emit m_doc.changed();   // back to the choice before
                return;
            }
        }
        m_doc.setDeblurTint(index, colour);
    });
    tintRow->addWidget(deblurColour);
    wholeLayout->insertWidget(wholeLayout->indexOf(heading) + 1, tintLine);
    auto *adds = new QWidget;
    auto *addsRow = new QHBoxLayout(adds);
    addsRow->setContentsMargins(0, theme::px(4), 0, 0);
    addsRow->setSpacing(theme::px(6));
    for (const auto &[label, shape, icon, help] :
         {std::tuple{QStringLiteral("Polygon"), MaskShape::Polygon, icons::Icon::Polygon,
                     QStringLiteral("Adds an outline through points you drag, with rounded corners, for a shape that "
                         "an oval does not fit.")},
          std::tuple{QStringLiteral("Oval"), MaskShape::Oval, icons::Icon::Oval,
                     QStringLiteral("Adds an oval. Drag its centre to move it, and its two other points to size, "
                         "stretch and turn it.")},
          std::tuple{QStringLiteral("Gradient"), MaskShape::Gradient, icons::Icon::Gradient,
                     QStringLiteral("Adds a straight transition between two lines, with full effect behind the first "
                         "line and none past the second. The distance between them is its softness.")}}) {
        auto *b = addButton(label, icon);
        b->setToolTip(help);
        connect(b, &QPushButton::clicked, this, [this, shape] { m_doc.addFocusMask(shape); });
        addsRow->addWidget(b);
    }
    addsRow->addStretch(1);
    auto *maskLines = linesButton(m_doc, this, m_refreshers);
    addsRow->addWidget(maskLines);
    wholeLayout->addWidget(adds);
    // the brush on a row of its own: four buttons do not fit the panel's width
    auto *brushes = new QWidget;
    auto *brushRow = new QHBoxLayout(brushes);
    brushRow->setContentsMargins(0, theme::px(2), 0, 0);
    brushRow->setSpacing(theme::px(6));
    {
        auto *b = addButton(QStringLiteral("Brush"));
        b->setToolTip(QStringLiteral(
            "Adds an area you paint on the picture.\n\n"
            "- Painted **freehand**, it covers what the brush goes over.\n"
            "- With **Auto Mask** it stops at edges.\n"
            "- With **Find object** the object model finds the object a stroke was drawn over and covers it up to its "
            "edge.\n\n"
            "Alt while painting takes paint away, Ctrl + wheel sizes the brush, and Escape or Return puts it down."));
        connect(b, &QPushButton::clicked, this, [this] { m_doc.addBrushMask(); });
        brushRow->addWidget(b);
        auto *colour = addButton(QStringLiteral("Colour"));
        colour->setToolTip(QStringLiteral(
            "Adds a mask of every part of the picture with the colours you pick, or within a band of lightness set "
            "under Range, or both. Click on the picture to pick a colour, and Shift + click to add one.\n\n"
            "To pick colours within another mask, use that mask's own Range instead."));
        connect(colour, &QPushButton::clicked, this, [this] { m_doc.addRangeMask(); });
        brushRow->addWidget(colour);
        auto *lightness = addButton(QStringLiteral("Lightness"));
        lightness->setToolTip(QStringLiteral(
            "Adds a mask of every part of the picture within a band of lightness, set with Toe, Shoulder and "
            "Smoothness. It starts with the lighter half.\n\n"
            "To use lightness within another mask, use that mask's own Range instead."));
        connect(lightness, &QPushButton::clicked, this, [this] { m_doc.addRangeMask(true); });
        brushRow->addWidget(lightness);
    }
    brushRow->addStretch(1);
    wholeLayout->addWidget(brushes);

    auto built = std::make_shared<QString>();
    auto rowRefreshers = std::make_shared<std::vector<std::function<void()>>>();
    m_refreshers.push_back([=, this] {
        const LensSimulation &l = m_doc.recipe().lens;
        whole->setVisible(l.usesFocusMask());
        empty->setVisible(l.masks.empty());
        maskLines->setVisible(!l.masks.empty());
        tintLine->setVisible(!l.masks.empty());
        {
            const QSignalBlocker block(deblurColour);
            deblurColour->setCurrentIndex(m_doc.deblurTint());
            deblurColour->setEnabled(m_doc.focusMaskTintShown());
        }
        {
            const QSignalBlocker block(tint);
            tint->setChecked(m_doc.focusMaskTintShown());
        }
        QString signature = QString::fromStdString(m_doc.selected());
        for (const FocusMask &m : l.masks)
            signature += QLatin1Char('|') + QString::fromStdString(m.id);
        if (signature != *built) {
            *built = signature;
            rowRefreshers->clear();
            while (QLayoutItem *item = rowsLayout->takeAt(0)) {
                delete item->widget();
                delete item;
            }
            for (const FocusMask &m : l.masks) {
                const std::string id = m.id;
                const bool selected = id == m_doc.selected();
                auto *row = new ItemRow(selected, [this, id] { m_doc.setSelected(id); });
                m_focusMaskRows[id] = row;
                auto *head = new QHBoxLayout;
                head->setSpacing(theme::px(5));
                auto *enabled = new QCheckBox;
                enabled->setToolTip(QStringLiteral("When off, the mask stays in the list and does nothing."));
                auto *name = new QLabel(QString::fromStdString(m.name));
                QFont f = theme::panelLabel();
                f.setWeight(selected ? QFont::DemiBold : QFont::Normal);
                name->setFont(f);
                auto *remove = deleteButton(QStringLiteral("Delete this focus mask."));
                head->addWidget(enabled);
                head->addWidget(name);
                head->addStretch(1);
                // a mask painted with the brush (or a colour or lightness mask narrowed by it): the brush taken up or put down
                if (m.shape == 3 || m.shape == 4) {
                    auto *paint = new QToolButton;
                    paint->setIcon(icons::icon(icons::Icon::Brush));
                    paint->setIconSize(QSize(theme::px(14), theme::px(14)));
                    paint->setCheckable(true);
                    paint->setChecked(selected && m_doc.brushing());
                    paint->setAutoRaise(true);
                    paint->setCursor(Qt::PointingHandCursor);
                    paint->setToolTip(m.shape == 3
                                          ? QStringLiteral("Turns painting into this mask on the picture on or off. "
                                              "Alt while painting takes paint away.")
                                          : QStringLiteral("Paints where this mask applies. With strokes, the mask "
                                              "keeps its colour or lightness only where you painted. Alt while "
                                              "painting takes paint away."));
                    connect(paint, &QToolButton::clicked, this, [this, id](bool on) {
                        m_doc.setSelected(id);
                        m_doc.setBrushing(on);
                    });
                    head->addWidget(paint);
                    rowRefreshers->push_back([this, id, paint] {
                        const QSignalBlocker block(paint);
                        paint->setChecked(m_doc.selected() == id && m_doc.brushing());
                    });
                }
                // a copy of the mask, or one acting where it does not
                auto *copy = new QToolButton;
                copy->setIcon(icons::icon(icons::Icon::Copy));
                copy->setIconSize(QSize(theme::px(14), theme::px(14)));
                copy->setAutoRaise(true);
                copy->setCursor(Qt::PointingHandCursor);
                copy->setPopupMode(QToolButton::InstantPopup);
                copy->setToolTip(QStringLiteral(
                    "Duplicates this mask below it.\n\n"
                    "With **Duplicate and Invert**, the copy acts where this mask does not and does the opposite "
                    "there. Its Invert is switched and its Deblur / blur is turned round, so +100% blur becomes -100% "
                    "deblur. This is useful, for example, to deblur the subject with one mask and blur everything "
                    "else with the other.\n\n"
                    "A gradient's copy is mirrored to the other side of the picture, so a gradient over the bottom "
                    "gets a copy over the top that fades the other way."));
                auto *copyMenu = new QMenu(copy);
                connect(copyMenu->addAction(QStringLiteral("Duplicate")), &QAction::triggered, this,
                        [this, id] { m_doc.duplicateFocusMask(id, false); });
                connect(copyMenu->addAction(QStringLiteral("Duplicate and Invert")), &QAction::triggered, this,
                        [this, id] { m_doc.duplicateFocusMask(id, true); });
                copy->setMenu(copyMenu);
                head->addWidget(copy);
                head->addWidget(remove);
                row->layout()->addLayout(head);
                auto change = [this, id](const std::function<void(FocusMask &)> &with) {
                    Recipe r = m_doc.recipe();
                    for (FocusMask &x : r.lens.masks)
                        if (x.id == id)
                            with(x);
                    m_doc.setRecipe(r);
                };
                connect(enabled, &QCheckBox::toggled, this, [change](bool on) { change([&](FocusMask &x) { x.enabled = on; }); });
                connect(remove, &QToolButton::clicked, this, [this, id] { m_doc.removeFocusMask(id); });
                ParamSlider *blur = nullptr, *feather = nullptr, *respectFocus = nullptr, *respectFalloff = nullptr,
                            *searchRadius = nullptr, *ratio = nullptr;
                QCheckBox *invert = nullptr, *adaptive = nullptr, *pickBlur = nullptr, *featherAlong = nullptr;
                ParamSlider *objectTolerance = nullptr;
                QLabel *pickedNote = nullptr;
                LinkButton *useSurroundings = nullptr;
                QCheckBox *twoPoints = nullptr, *pickSecond = nullptr;
                ParamSlider *pointWeight = nullptr;
                if (selected) {
                    blur = new ParamSlider(QStringLiteral("Deblur / blur"), -100, 100, 0, 0, QStringLiteral("%"));
                    blur->setOrigin(0);
                    blur->setHelp(QStringLiteral(
                        "Sets what the mask does to the blur of what it covers.\n\n"
                        "- The middle (0%) changes nothing.\n"
                        "- To the left the mask gives less blur, and it is sharp at -100%.\n"
                        "- To the right it gives more blur. At 100% it blurs as much as the lens settings blur the "
                        "most blurred point of the frame (or, with Adaptive blur, of the mask's surroundings or a "
                        "picked point), never more, and only as far as Respect focus area allows.\n\n"
                        "With a depth map the mask acts on the blur the depth gives each point."));
                    connect(blur, &ParamSlider::valueChanged, this, [this, change](double v) {
                        change([&](FocusMask &x) { x.amount = v; });
                        m_doc.pulseFocusMaskTint();
                    });
                    connect(blur, &ParamSlider::pressedChanged, this, [doc = &m_doc](bool on) { doc->holdFocusMaskTint(on); });
                    row->layout()->addWidget(blur);
                    auto respectSlider = [&](const QString &title, const QString &help, double FocusMask::*member) {
                        auto *s = new ParamSlider(title, 0, 100, 100, 0, QStringLiteral("%"));
                        s->setSubItem(true);
                        s->setHelp(help);
                        connect(s, &ParamSlider::valueChanged, this, [this, change, member](double v) {
                            change([&](FocusMask &x) { x.*member = v; });
                            m_doc.pulseFocusMaskTint();
                        });
                        connect(s, &ParamSlider::pressedChanged, this, [doc = &m_doc](bool on) { doc->holdFocusMaskTint(on); });
                        row->layout()->addWidget(s);
                        return s;
                    };
                    respectFocus = respectSlider(
                        QStringLiteral("Respect focus area"),
                        QStringLiteral("For blur (right of the middle), sets how much the focus shape's sharp area is "
                            "kept sharp under the mask.\n\n"
                            "Higher values keep more of the sharp area sharp, and 100% keeps it wholly sharp. Lower "
                            "values let the mask blur it too, and at 0% the mask blurs it as much as anything else it "
                            "covers."),
                        &FocusMask::respectFocus);
                    respectFalloff = respectSlider(
                        QStringLiteral("Respect fall-off"),
                        QStringLiteral("For **blur** (right of the middle), sets how much the added blur follows the "
                            "focus fall-off past the sharp area. Higher values make it grow with the fall-off, so the "
                            "transition from sharp to blurred keeps its course. Lower values make the fall-off count "
                            "less, and at 0% everything past the sharp area gets the same added blur. It has no "
                            "effect at Respect focus area 0%.\n\n"
                            "With **Adaptive deblur** (left of the middle), higher values keep more of the fall-off "
                            "under the mask, so what lies further from the focus stays more blurred, only less (at "
                            "100% and -100% a third of the root, approx. 6% of the blur). At 0% the mask goes as "
                            "sharp as its surroundings allow."),
                        &FocusMask::respectFalloff);
                    adaptive = new QCheckBox(m.amount < 0 ? QStringLiteral("Adaptive deblur") : QStringLiteral("Adaptive blur"));
                    adaptive->setFont(theme::panelSmall());
                    adaptive->setToolTip(QStringLiteral(
                        "**Adaptive blur** (right of the middle)\n"
                        "- When on, the mask at 100% blurs as much as its surroundings, which is the most blurred "
                        "point the focus shape gives within Search radius outside its outline (or the picked point), "
                        "so a mask near the sharp area blurs less.\n"
                        "- When off, the mask at 100% blurs as much as the most blurred point of the whole frame.\n\n"
                        "**Adaptive deblur** (left of the middle)\n"
                        "- When on, the mask's most blurred point at -100% comes down to the least blurred point "
                        "within Search radius outside its outline (or the picked point), and the rest of the mask "
                        "follows in proportion, so the mask matches what surrounds it. Respect fall-off keeps part of "
                        "the fall-off.\n"
                        "- When off, the mask is sharp at -100%."));
                    connect(adaptive, &QCheckBox::toggled, this, [this, change](bool on) {
                        change([&](FocusMask &x) { x.adaptive = on; });
                        m_doc.pulseFocusMaskTint();
                    });
                    row->layout()->addWidget(adaptive);
                    searchRadius = new ParamSlider(QStringLiteral("Search radius"), 1, 1000, 100, 0, QStringLiteral(" px"));
                    searchRadius->setSubItem(true);
                    searchRadius->setExponent(2);
                    searchRadius->setHelp(QStringLiteral(
                        "With Adaptive blur / deblur, sets how far outside the mask's outline, in pixels of the "
                        "full-size photo, the mask looks for the blur it takes on.\n\n"
                        "Higher values reach further out. Blur then often finds more blurred parts and blurs more, "
                        "and deblur finds less blurred parts and sharpens more. With lower values only what lies "
                        "right beside the mask counts.\n\n"
                        "It is not used while a point is picked."));
                    connect(searchRadius, &ParamSlider::valueChanged, this,
                            [change](double v) { change([&](FocusMask &x) { x.searchRadius = v; }); });
                    connect(searchRadius, &ParamSlider::pressedChanged, this, [doc = &m_doc](bool on) { doc->holdFocusMaskTint(on); });
                    row->layout()->addWidget(searchRadius);
                    pickBlur = new QCheckBox(QStringLiteral("Pick blur on the picture"));
                    pickBlur->setFont(theme::panelSmall());
                    pickBlur->setToolTip(QStringLiteral(
                        "While on, a click anywhere on the picture picks the point whose blur the mask takes.\n\n"
                        "- At +100% the mask blurs as much as the focus shape blurs that point.\n"
                        "- At -100% its most blurred point comes down to that point's blur.\n\n"
                        "Picking turns Adaptive on and replaces Search radius. The blur is the focus shape's at that "
                        "point, before masks and the depth map. Escape or Return ends picking."));
                    connect(pickBlur, &QCheckBox::toggled, this, [this](bool on) { m_doc.setBlurPicking(on); });
                    row->layout()->addWidget(pickBlur);
                    pickedNote = new QLabel;
                    pickedNote->setFont(theme::panelSmall());
                    pickedNote->setWordWrap(true);
                    row->layout()->addWidget(pickedNote);
                    useSurroundings = new LinkButton(QStringLiteral("Use the surroundings instead"));
                    useSurroundings->setToolTip(QStringLiteral(
                        "Forgets the picked point, so the mask takes its blur from its surroundings within Search radius "
                        "again."));
                    connect(useSurroundings, &QPushButton::clicked, this,
                            [change](bool) { change([&](FocusMask &x) { x.fromPoint = false; }); });
                    row->layout()->addWidget(useSurroundings);
                    twoPoints = new QCheckBox(QStringLiteral("Blend to a second point"));
                    twoPoints->setFont(theme::panelSmall());
                    twoPoints->setToolTip(QStringLiteral(
                        "With a picked point, pick a second one. The mask's blur then runs smoothly from the first "
                        "point's blur to the second's along the line between them (the dashed line on the picture). "
                        "Before point 1 the mask takes point 1's blur, and past point 2 it takes point 2's.\n\n"
                        "This suits a twig or stem that runs away from the sharp area, with point 1 near the sharp "
                        "area and point 2 further out.\n\n"
                        "Turning it on starts picking point 2."));
                    connect(twoPoints, &QCheckBox::toggled, this, [this, change](bool on) {
                        change([&](FocusMask &x) {
                            x.twoPoints = on;
                            // not picked yet: on the first point, so nothing changes until it is
                            if (on && x.point2X == FocusMask{}.point2X && x.point2Y == FocusMask{}.point2Y) {
                                x.point2X = x.pointX;
                                x.point2Y = x.pointY;
                            }
                        });
                        if (on)
                            m_doc.setBlurPicking(true, 2);
                    });
                    row->layout()->addWidget(twoPoints);
                    pickSecond = new QCheckBox(QStringLiteral("Pick point 2 on the picture"));
                    pickSecond->setFont(theme::panelSmall());
                    pickSecond->setToolTip(QStringLiteral(
                        "While on, a click on the picture moves point 2, where the blend ends. Pick blur on the "
                        "picture moves point 1. Escape or Return ends picking."));
                    connect(pickSecond, &QCheckBox::toggled, this, [this](bool on) { m_doc.setBlurPicking(on, 2); });
                    row->layout()->addWidget(pickSecond);
                    pointWeight = new ParamSlider(QStringLiteral("Weight"), -100, 100, 0, 0);
                    pointWeight->setOrigin(0);
                    pointWeight->setSubItem(true);
                    pointWeight->setHelp(QStringLiteral(
                        "Sets how the blend between the two points runs.\n\n"
                        "- At 0 it runs evenly and is half way at the middle of the line.\n"
                        "- To the left, point 1's blur reaches further along the line and the change comes late, near "
                        "point 2.\n"
                        "- To the right, point 2's blur reaches further back and the change comes early, near point "
                        "1."));
                    connect(pointWeight, &ParamSlider::valueChanged, this, [this, change](double v) {
                        change([&](FocusMask &x) { x.pointWeight = v; });
                        m_doc.pulseFocusMaskTint();
                    });
                    connect(pointWeight, &ParamSlider::pressedChanged, this, [doc = &m_doc](bool on) { doc->holdFocusMaskTint(on); });
                    row->layout()->addWidget(pointWeight);
                    if (m.shape == int(MaskShape::Oval)) {
                        ratio = new ParamSlider(QStringLiteral("Ratio"), 0.1, 10, 1, 2);
                        ratio->setExponent(2);
                        ratio->setHelp(QStringLiteral(
                            "Sets the oval's second axis over its first (the handle drawn first).\n\n"
                            "- At 1 the oval is a circle.\n"
                            "- Higher values make it longer along the second axis.\n"
                            "- Lower values make it longer along the first.\n\n"
                            "Setting it makes the two axes square to each other. Shift while dragging an axis handle "
                            "keeps it."));
                        connect(ratio, &ParamSlider::valueChanged, this, [this, change](double v) {
                            const double aspect = m_doc.frameAspect();
                            change([&](FocusMask &x) {
                                if (x.points.size() < 3)
                                    return;
                                // in pixels of the frame: x scaled by its aspect
                                const double ux = (x.points[1].x - x.points[0].x) * aspect, uy = x.points[1].y - x.points[0].y;
                                const double vx = (x.points[2].x - x.points[0].x) * aspect, vy = x.points[2].y - x.points[0].y;
                                if (std::hypot(ux, uy) < 1e-9)
                                    return;
                                const double side = ux * vy - uy * vx < 0 ? -1 : 1;
                                x.points[2].x = x.points[0].x + side * -uy * v / aspect;
                                x.points[2].y = x.points[0].y + side * ux * v;
                            });
                        });
                        row->layout()->addWidget(ratio);
                    }
                    if (m.shape == int(MaskShape::Gradient)) {
                        feather = new ParamSlider(QStringLiteral("Feather"), 0, 0.25, 0, 3);
                        feather->setHelp(QStringLiteral(
                            "Softens the gradient's ends, as a fraction of the frame's short side.\n\n"
                            "At 0 the gradient starts at its first line and ends at its second, with a visible change "
                            "of course at both. With higher values the fade starts before the first line and runs on "
                            "past the second, so two opposite gradients blend into each other more smoothly."));
                        connect(feather, &ParamSlider::valueChanged, this,
                                [change](double v) { change([&](FocusMask &x) { x.gradientFeather = v; }); });
                        row->layout()->addWidget(feather);
                    } else {
                        feather = new ParamSlider(QStringLiteral("Feather"), 0, 0.25, 0.04, 3);
                        feather->setHelp(QStringLiteral(
                            "Sets how wide the mask's edge fades, as a fraction of the frame's short side.\n\n"
                            "Lower values give a harder edge, which can show as a line where sharp meets blurred. At "
                            "0 the edge is still approx. 0.4% of the frame's long side wide. Higher values give a "
                            "wider transition, which also reaches further inside and outside the outline.\n\n"
                            "With Feather along object it sets how far the fade runs along the object, outward from "
                            "the mask. A colour or lightness mask without brush strokes has an edge only with Feather "
                            "along object."));
                        connect(feather, &ParamSlider::valueChanged, this,
                                [change](double v) { change([&](FocusMask &x) { x.feather = v; }); });
                        row->layout()->addWidget(feather);
                        featherAlong = new QCheckBox(QStringLiteral("Feather along object"));
                        featherAlong->setFont(theme::panelSmall());
                        featherAlong->setToolTip(tips::withDetail(
                            QStringLiteral("Feather fades the mask out along picture areas that look like the masked "
                                           "area, instead of in all directions. The masked area itself stays at full "
                                           "strength."),
                            QStringLiteral("The fade runs only outward. Its length is Feather, measured along pixels "
                                           "whose colour is close to the masked area's (Object tolerance). Across "
                                           "pixels that differ, or across a sharp colour edge, it stops within a few "
                                           "pixels.\n\n"
                                           "Like Range, it is worked out from the picture as shot, at the focus map's "
                                           "size (at most 1024 pixels long). Until it is ready the plain Feather "
                                           "applies. Invert and Range act on the result.")));
                        connect(featherAlong, &QCheckBox::toggled, this,
                                [change](bool on) { change([&](FocusMask &x) { x.featherAlong = on; }); });
                        row->layout()->addWidget(featherAlong);
                        objectTolerance = new ParamSlider(QStringLiteral("Object tolerance"), 0, 100, 25, 0);
                        objectTolerance->setSubItem(true);
                        objectTolerance->setHelp(QStringLiteral(
                            "Sets how unlike the masked area a pixel may be and still carry the feather.\n\n"
                            "With higher values, colours that differ more from the masked area still count as the "
                            "object, so the feather spreads further, also into a background of a similar colour. With "
                            "lower values the feather stays on closer matches and can stop early where the object's "
                            "colour changes."));
                        connect(objectTolerance, &ParamSlider::valueChanged, this,
                                [change](double v) { change([&](FocusMask &x) { x.objectTolerance = v; }); });
                        connect(objectTolerance, &ParamSlider::pressedChanged, this,
                                [doc = &m_doc](bool on) { doc->holdFocusMaskTint(on); });
                        row->layout()->addWidget(objectTolerance);
                    }
                    invert = new QCheckBox(QStringLiteral("Invert"));
                    invert->setFont(theme::panelSmall());
                    invert->setToolTip(QStringLiteral("The mask acts outside its outline instead of inside it."));
                    connect(invert, &QCheckBox::toggled, this, [change](bool on) { change([&](FocusMask &x) { x.inverted = on; }); });
                    row->layout()->addWidget(invert);
                    if (m.shape == 3 || m.shape == 4)
                        rowRefreshers->push_back(brushControls(row->layout(), id));
                    rowRefreshers->push_back(rangeControls(row->layout(), id));
                }
                rowsLayout->addWidget(row);
                // shown now: one added while its section is on screen was not
                row->show();
                rowRefreshers->push_back([this, id, enabled, blur, respectFocus, respectFalloff, adaptive, searchRadius, feather,
                                          invert, pickBlur, pickedNote, useSurroundings, ratio, featherAlong,
                                          objectTolerance, twoPoints, pickSecond, pointWeight] {
                    for (const FocusMask &x : m_doc.recipe().lens.masks) {
                        if (x.id != id)
                            continue;
                        const QSignalBlocker block(enabled);
                        enabled->setChecked(x.enabled);
                        if (blur) {
                            blur->setValue(x.amount);
                            respectFocus->setValue(x.respectFocus);
                            respectFalloff->setValue(x.respectFalloff);
                            // without a focus shape there is no sharp area to respect and no shape's blur to adapt to
                            const bool shapeOn = m_doc.recipe().lens.focusShapeOn;
                            // they act only on the blur side
                            respectFocus->setEnabled(x.amount > 0 && shapeOn);
                            // ... and Respect fall-off on the deblur side under Adaptive deblur
                            respectFalloff->setEnabled(shapeOn && ((x.amount > 0 && x.respectFocus > 0) || (x.amount < 0 && x.adaptive)));
                            {
                                const QSignalBlocker blockAdaptive(adaptive);
                                adaptive->setChecked(x.adaptive);
                            }
                            adaptive->setText(x.amount < 0 ? QStringLiteral("Adaptive deblur") : QStringLiteral("Adaptive blur"));
                            adaptive->setEnabled(x.amount != 0 && shapeOn);
                            searchRadius->setValue(x.searchRadius);
                            const bool picked = x.adaptive && x.fromPoint && shapeOn;
                            searchRadius->setEnabled(x.amount != 0 && x.adaptive && !picked && shapeOn);
                            const bool picking = m_doc.blurPicking() && m_doc.selected() == id;
                            const bool second = picking && m_doc.blurPickingPoint() == 2 && picked;
                            {
                                const QSignalBlocker blockPick(pickBlur);
                                pickBlur->setChecked(picking && !second);
                            }
                            pickBlur->setEnabled(x.amount != 0 && shapeOn);
                            const bool blend = picked && x.twoPoints;
                            pickedNote->setText(second   ? QStringLiteral("Click on the picture to pick point 2.")
                                                : picking ? QStringLiteral("Click on the picture to pick the blur.")
                                                : blend   ? QStringLiteral("The blur runs from point 1 to point 2 (the "
                                                    "numbered rings).")
                                                : picked  ? QStringLiteral("The blur is taken from the picked point "
                                                    "(the ring with a cross).")
                                                          : QString());
                            pickedNote->setVisible(!pickedNote->text().isEmpty());
                            useSurroundings->setVisible(picked);
                            {
                                const QSignalBlocker blockTwo(twoPoints), blockSecond(pickSecond);
                                twoPoints->setChecked(x.twoPoints);
                                pickSecond->setChecked(second);
                            }
                            twoPoints->setVisible(picked);
                            pickSecond->setVisible(blend);
                            pointWeight->setVisible(blend);
                            pointWeight->setValue(x.pointWeight);
                            if (feather && x.shape == int(MaskShape::Gradient)) {
                                feather->setValue(x.gradientFeather);
                            } else if (feather) {
                                feather->setValue(x.feather);
                                // a colour or lightness mask's Feather acts on its strokes or along the object
                                feather->setEnabled(x.shape != 4 || x.featherAlong || !x.strokes.empty());
                                const QSignalBlocker blockAlong(featherAlong);
                                featherAlong->setChecked(x.featherAlong);
                                objectTolerance->setValue(x.objectTolerance);
                                objectTolerance->setEnabled(x.featherAlong);
                            }
                            if (ratio && x.points.size() >= 3) {
                                const double aspect = m_doc.frameAspect();
                                const double u = std::hypot((x.points[1].x - x.points[0].x) * aspect, x.points[1].y - x.points[0].y);
                                const double v = std::hypot((x.points[2].x - x.points[0].x) * aspect, x.points[2].y - x.points[0].y);
                                if (u > 1e-9) {
                                    const QSignalBlocker blockRatio(ratio);
                                    ratio->setValue(std::clamp(v / u, 0.1, 10.0));
                                }
                            }
                            const QSignalBlocker blockInvert(invert);
                            invert->setChecked(x.inverted);
                        }
                    }
                });
            }
        }
        for (const auto &refresh : *rowRefreshers)
            refresh();
    });
}

// MARK: - Dodge & Burn

void Inspector::buildMasks()
{
    auto *section = new Section(QStringLiteral("Dodge & Burn"),
                                QStringLiteral("Masks change print exposure, so they roll into paper black the way a "
                                               "real burn does."));
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();
    auto *empty = note(QStringLiteral("Add a mask, then drag on the image to place its points."));
    body->addWidget(empty);
    auto *rows = new QWidget;
    auto *rowsLayout = new QVBoxLayout(rows);
    rowsLayout->setContentsMargins(0, theme::px(0), 0, 0);
    rowsLayout->setSpacing(theme::px(2));
    body->addWidget(rows);
    auto *adds = new QWidget;
    auto *addsRow = new QHBoxLayout(adds);
    addsRow->setContentsMargins(0, theme::px(4), 0, 0);
    addsRow->setSpacing(theme::px(6));
    for (const auto &[label, shape, icon] :
         {std::tuple{QStringLiteral("Polygon"), MaskShape::Polygon, icons::Icon::Polygon},
          std::tuple{QStringLiteral("Oval"), MaskShape::Oval, icons::Icon::Oval},
          std::tuple{QStringLiteral("Gradient"), MaskShape::Gradient, icons::Icon::Gradient}}) {
        auto *b = addButton(label, icon);
        connect(b, &QPushButton::clicked, this, [this, shape] { m_doc.addMask(shape); });
        addsRow->addWidget(b);
    }
    addsRow->addStretch(1);
    auto *maskLines = linesButton(m_doc, this, m_refreshers);
    addsRow->addWidget(maskLines);
    body->addWidget(adds);

    auto built = std::make_shared<QString>();
    auto rowRefreshers = std::make_shared<std::vector<std::function<void()>>>();
    m_refreshers.push_back([=, this] {
        const Recipe &r = m_doc.recipe();
        empty->setVisible(r.masks.empty());
        maskLines->setVisible(!r.masks.empty());
        QString signature = QString::fromStdString(m_doc.selected()) + QLatin1Char('#') + vocabularyName(m_vocabulary);
        for (const LocalMask &m : r.masks)
            signature += QLatin1Char('|') + QString::fromStdString(m.id);
        if (signature != *built) {
            *built = signature;
            rowRefreshers->clear();
            while (QLayoutItem *item = rowsLayout->takeAt(0)) {
                delete item->widget();
                delete item;
            }
            for (const LocalMask &m : r.masks) {
                const std::string id = m.id;
                const bool selected = id == m_doc.selected();
                auto *row = new ItemRow(selected, [this, id] { m_doc.setSelected(id); });
                auto *head = new QHBoxLayout;
                head->setSpacing(theme::px(5));
                auto *enabled = new QCheckBox;
                auto *name = new QLabel(QString::fromStdString(m.name));
                QFont f = theme::panelLabel();
                f.setWeight(selected ? QFont::DemiBold : QFont::Normal);
                name->setFont(f);
                auto *remove = deleteButton(QStringLiteral("Delete this mask."));
                head->addWidget(enabled);
                head->addWidget(name);
                head->addStretch(1);
                head->addWidget(remove);
                row->layout()->addLayout(head);
                auto edit = [this, id](const std::function<void(LocalMask &)> &change) {
                    Recipe r = m_doc.recipe();
                    for (LocalMask &x : r.masks)
                        if (x.id == id)
                            change(x);
                    m_doc.setRecipe(r);
                };
                connect(enabled, &QCheckBox::toggled, this, [edit](bool on) { edit([&](LocalMask &x) { x.enabled = on; }); });
                connect(remove, &QToolButton::clicked, this, [this, id] { m_doc.removeMask(id); });
                ParamSlider *stops = nullptr, *feather = nullptr, *grade = nullptr;
                QCheckBox *invert = nullptr;
                if (selected) {
                    const ControlSpec &exposureSpec = controls::maskExposure, &gradeSpec = controls::maskContrast;
                    stops = new ParamSlider(exposureSpec.name(m_vocabulary), exposureSpec.low, exposureSpec.high, 0,
                                            exposureSpec.decimals, exposureSpec.unit);
                    connect(stops, &ParamSlider::valueChanged, this, [edit](double v) {
                        edit([&](LocalMask &x) { x.stops = controls::maskExposure.toPhysical(v); });
                    });
                    feather = new ParamSlider(QStringLiteral("Feather"), 0, 0.25, 0.04, 3);
                    connect(feather, &ParamSlider::valueChanged, this,
                            [edit](double v) { edit([&](LocalMask &x) { x.feather = v; }); });
                    grade = new ParamSlider(gradeSpec.name(m_vocabulary), gradeSpec.low, gradeSpec.high, 0,
                                            gradeSpec.decimals, gradeSpec.unit);
                    connect(grade, &ParamSlider::valueChanged, this, [edit](double v) {
                        edit([&](LocalMask &x) { x.grade = controls::maskContrast.toPhysical(v); });
                    });
                    invert = new QCheckBox(QStringLiteral("Invert"));
                    invert->setFont(theme::panelSmall());
                    connect(invert, &QCheckBox::toggled, this, [edit](bool on) { edit([&](LocalMask &x) { x.inverted = on; }); });
                    for (QWidget *w : {static_cast<QWidget *>(stops), static_cast<QWidget *>(feather),
                                       static_cast<QWidget *>(grade), static_cast<QWidget *>(invert)})
                        row->layout()->addWidget(w);
                }
                rowsLayout->addWidget(row);
                // shown now: one added while its section is on screen was not
                row->show();
                rowRefreshers->push_back([this, id, enabled, stops, feather, grade, invert] {
                    for (const LocalMask &x : m_doc.recipe().masks) {
                        if (x.id != id)
                            continue;
                        const QSignalBlocker block(enabled);
                        enabled->setChecked(x.enabled);
                        if (stops) {
                            stops->setValue(controls::maskExposure.fromPhysical(x.stops));
                            stops->setHelp(controls::maskExposure.help(m_vocabulary, x.stops));
                            feather->setValue(x.feather);
                            grade->setValue(controls::maskContrast.fromPhysical(x.grade));
                            grade->setHelp(controls::maskContrast.help(m_vocabulary, x.grade));
                            const QSignalBlocker blockInvert(invert);
                            invert->setChecked(x.inverted);
                        }
                    }
                });
            }
        }
        for (const auto &refresh : *rowRefreshers)
            refresh();
    });
}

// MARK: - Bloom & Glow

void Inspector::buildEffects()
{
    auto *section = new Section(
        QStringLiteral("Bloom & Glow"),
        QStringLiteral("Bloom spreads the highlights softly; glow adds light around them. Laid on the finished print, "
                       "with sizes that follow the frame, so the preview matches the export."),
        false);
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();
    // the effects, all off until first touched
    auto look = [this] { return m_doc.recipe().effects.value_or(GlowLook::off()); };
    auto editLook = [this, look](const std::function<void(GlowLook &)> &change) {
        Recipe r = m_doc.recipe();
        GlowLook g = look();
        change(g);
        r.effects = g;
        m_doc.setRecipe(r);
    };
    auto lookSlider = [&](const QString &title, double low, double high, double def, const QString &unit,
                          double GlowLook::Bloom::*bloomValue, double GlowLook::Glow::*glowValue, const QString &help) {
        auto *s = new ParamSlider(title, low, high, def, 0, unit);
        // Alt while dragging shows the effect's selection alone: as it is
        // for the threshold's sliders, spread by the blur for the others
        const bool spread = bloomValue ? bloomValue != &GlowLook::Bloom::threshold && bloomValue != &GlowLook::Bloom::softness
                                       : glowValue != &GlowLook::Glow::threshold;
        const QString mask = spread
            ? QStringLiteral("Hold Alt while dragging to see the highlights it selects, spread by its Size. White is "
                "fully selected and black is not selected at all.")
            : QStringLiteral("Hold Alt while dragging to see the highlights it selects. White is fully selected and "
                "black is not selected at all.");
        s->setHelp(help.isEmpty() ? mask : tips::withDetail(help, mask));
        connect(s, &ParamSlider::altDragChanged, this, [this, bloomValue, spread](bool on) {
            m_doc.setEffectMask(on ? (bloomValue ? 1 : 2) : 0, spread);
        });
        connect(s, &ParamSlider::valueChanged, this, [editLook, bloomValue, glowValue](double v) {
            editLook([&](GlowLook &g) {
                if (bloomValue)
                    g.bloom.*bloomValue = v;
                else
                    g.glow.*glowValue = v;
            });
        });
        m_refreshers.push_back([s, look, bloomValue, glowValue] {
            const GlowLook g = look();
            s->setValue(bloomValue ? g.bloom.*bloomValue : g.glow.*glowValue);
        });
        return s;
    };

    auto *bloom = new ToggleRow(QStringLiteral("Bloom"));
    bloom->setHelp(QStringLiteral(
        "Diffusion, like a mist filter on the lens: highlights bleed softly into darker surroundings and contrast "
        "falls around them, but nothing gets brighter than the highlight it came from. The Photoshop Pro Mist "
        "recipe: highlights selected, blurred and blended back with Lighten."));
    connect(bloom, &ToggleRow::toggled, this, [editLook](bool on) { editLook([&](GlowLook &g) { g.bloom.enabled = on; }); });
    body->addWidget(bloom);
    auto *bloomControls = new QWidget;
    auto *bloomLayout = new QVBoxLayout(bloomControls);
    bloomLayout->setContentsMargins(0, theme::px(0), 0, 0);
    bloomLayout->setSpacing(theme::px(5));
    bloomLayout->addWidget(lookSlider(QStringLiteral("Amount"), 0, 200, 100, QStringLiteral(" %"), &GlowLook::Bloom::amount,
                                      nullptr, QStringLiteral("Layer opacity. Above 100 % it stacks like duplicated layers.")));
    bloomLayout->addWidget(lookSlider(QStringLiteral("Size"), 0, 100, 45, {}, &GlowLook::Bloom::size, nullptr,
                                      QStringLiteral("Blur radius, relative to the frame.")));
    bloomLayout->addWidget(lookSlider(QStringLiteral("Threshold"), 0, 100, 80, {}, &GlowLook::Bloom::threshold, nullptr,
                                      QStringLiteral("How bright a highlight must be to bloom. Lower includes more "
                                                     "midtones.")));
    auto *more = new Disclosure(QStringLiteral("More"));
    more->body()->addWidget(lookSlider(QStringLiteral("Softness"), 0, 100, 100, QStringLiteral(" %"),
                                       &GlowLook::Bloom::softness, nullptr,
                                       QStringLiteral("How gradually highlights above the threshold are selected.")));
    auto *blend = new Choice(QStringLiteral("Blend"));
    blend->addItem(QStringLiteral("Lighten"), QStringLiteral("lighten"));
    blend->addItem(QStringLiteral("Screen"), QStringLiteral("screen"));
    blend->addItem(QStringLiteral("Add"), QStringLiteral("add"));
    connect(blend, &Choice::chosen, this,
            [editLook](const QVariant &v) { editLook([&](GlowLook &g) { g.bloom.blend = v.toString().toStdString(); }); });
    more->body()->addWidget(blend);
    more->body()->addWidget(lookSlider(QStringLiteral("Haze"), 0, 100, 0, {}, &GlowLook::Bloom::haze, nullptr,
                                       QStringLiteral("A wide veil over the whole frame, like a physical mist filter: it "
                                                      "lifts the shadows and lowers contrast.")));
    bloomLayout->addWidget(more);
    body->addWidget(bloomControls);

    auto *glow = new ToggleRow(QStringLiteral("Glow"));
    glow->setHelp(QStringLiteral(
        "Added light, like the halo round a street lamp: the blurred highlights are added on top in linear light, so "
        "bright areas and what is near them get brighter. NegPy-style."));
    connect(glow, &ToggleRow::toggled, this, [editLook](bool on) { editLook([&](GlowLook &g) { g.glow.enabled = on; }); });
    body->addWidget(glow);
    auto *glowControls = new QWidget;
    auto *glowLayout = new QVBoxLayout(glowControls);
    glowLayout->setContentsMargins(0, theme::px(0), 0, 0);
    glowLayout->setSpacing(theme::px(5));
    glowLayout->addWidget(lookSlider(QStringLiteral("Amount"), 0, 100, 30, {}, nullptr, &GlowLook::Glow::amount, {}));
    glowLayout->addWidget(lookSlider(QStringLiteral("Size"), 0, 100, 40, {}, nullptr, &GlowLook::Glow::size, {}));
    glowLayout->addWidget(lookSlider(QStringLiteral("Threshold"), 0, 100, 50, {}, nullptr, &GlowLook::Glow::threshold,
                                     QStringLiteral("How bright an area must be to glow.")));
    body->addWidget(glowControls);

    auto *reset = new LinkButton(QStringLiteral("Reset bloom & glow"));
    connect(reset, &QPushButton::clicked, this, [this] {
        Recipe r = m_doc.recipe();
        r.effects.reset();
        m_doc.setRecipe(r);
    });
    body->addWidget(reset);

    m_refreshers.push_back([=] {
        const GlowLook g = look();
        bloom->setChecked(g.bloom.enabled);
        bloomControls->setVisible(g.bloom.enabled);
        blend->setCurrent(QString::fromStdString(g.bloom.blend));
        glow->setChecked(g.glow.enabled);
        glowControls->setVisible(g.glow.enabled);
    });
}

// MARK: - Film Character

void Inspector::buildFilmCharacter()
{
    auto *section = new Section(QStringLiteral("Film Character"), {}, false);
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();

    // A black-and-white film has no couplers, but development holds itself
    // back the same way; the engine runs it as one layer's own inhibition.
    auto *edges = new QWidget;
    auto *edgesLayout = new QVBoxLayout(edges);
    edgesLayout->setContentsMargins(0, theme::px(0), 0, 0);
    edgesLayout->setSpacing(theme::px(5));
    edgesLayout->addWidget(toggle(
        QStringLiteral("Edge effects"), &Recipe::couplersEnabled,
        QStringLiteral("Development's by-products spread out of dense areas and hold back development beside them, so "
                       "every edge comes out crisper: the adjacency effect behind silver film's acutance. Matched to "
                       "each film's published sharpness, or to Kodak's measured Tri-X in D-76 for a film that "
                       "publishes none.")));
    edgesLayout->addWidget(slider(QStringLiteral("Edge effect"), 0, 2, 1, 2, {}, &Recipe::couplersAmount,
                                  QStringLiteral("How strongly development holds back next to dense areas. 1 is the "
                                                 "developer the film's sheet measures, D-76 for most; above that "
                                                 "leans toward a dilute acutance developer such as Rodinal; 0 is "
                                                 "none.")));
    auto *edgeWidth = slider(QStringLiteral("Edge width"), 0, 3, 1, 2, {}, &Recipe::couplersDiffusion,
                             QStringLiteral("How far the by-products spread before they act. Wider reads as local "
                                            "contrast more than as edge sharpness."));
    edgesLayout->addWidget(edgeWidth);
    edgesLayout->addWidget(hairline());
    body->addWidget(edges);

    auto *couplers = new QWidget;
    auto *couplersLayout = new QVBoxLayout(couplers);
    couplersLayout->setContentsMargins(0, theme::px(0), 0, 0);
    couplersLayout->setSpacing(theme::px(5));
    couplersLayout->addWidget(toggle(
        QStringLiteral("DIR couplers"), &Recipe::couplersEnabled,
        QStringLiteral("Inhibitors released as density forms, cutting density in neighbouring layers. This is where a "
                       "film's saturation and edge sharpness come from: a datasheet curve alone does not look like "
                       "film.")));
    couplersLayout->addWidget(slider(QStringLiteral("Coupler amount"), 0, 2, 1, 2, {}, &Recipe::couplersAmount));
    // a stock whose published MTF shows no edge effect (Provia 400X) has an
    // inhibitor with no reach: nothing to widen
    auto *diffusion = slider(QStringLiteral("Coupler diffusion"), 0, 3, 1, 2, {}, &Recipe::couplersDiffusion,
                             QStringLiteral("How far the inhibitor spreads before it acts. Wider diffusion reads as "
                                            "local contrast and apparent sharpness."));
    couplersLayout->addWidget(diffusion);
    couplersLayout->addWidget(hairline());
    body->addWidget(couplers);

    body->addWidget(toggle(QStringLiteral("Halation"), &Recipe::halationEnabled,
                           QStringLiteral("Light passing through the emulsion, reflecting off the base and coming "
                                          "back: the red bloom around bright edges.")));
    body->addWidget(slider(QStringLiteral("Halation"), 0, 4, 1, 2, {}, &Recipe::halationAmount));
    body->addWidget(slider(QStringLiteral("Halation size"), 0.2, 4, 1, 2, {}, &Recipe::halationScale));
    auto *lampLight = slider(QStringLiteral("Lamp light"), 0, 200, 100, 0, QStringLiteral("%"), &Recipe::halationLamps,
                           tips::text(QStringLiteral("Sets how much of a clipped lamp's estimated real light the "
                               "halation spreads. Higher values give a stronger red halo around lamps, and 0% spreads "
                               "only what the raw recorded."),
                           QStringLiteral("Sets how much of a clipped lamp's estimated real light the halation spreads. "
                               "The raw file clips a lamp far below its real luminance.\n\n"
                               "- 100% restores the estimate from the camera lens's halo, approx. 20-40 times what "
                               "each clipped pixel recorded.\n"
                               "- Lower values give a weaker red halo around lamps, down to only what the raw "
                               "recorded at 0%.\n"
                               "- Higher values give a stronger one.\n\n"
                               "Clipped areas larger than a lamp (radius approx. 1% of the diagonal), such as a lit wall, "
                               "a window or a white sky, receive less of the estimate as their size increases, because "
                               "their luminance is only a few times the clipping level. Other highlights are unaffected.")));
    lampLight->setSubItem(true);
    body->addWidget(lampLight);
    auto *lampThreshold = slider(QStringLiteral("Threshold"), 10, 95, 50, 0, QStringLiteral("%"), &Recipe::halationThreshold,
                           tips::text(QStringLiteral("Sets which highlights count as lamps for Lamp light. Lower "
                               "values include dimmer ones, such as lit windows, and higher values keep only the "
                               "brightest lamp cores."),
                           QStringLiteral("Sets how bright a highlight must be, as a share of the frame's brightest "
                               "pixels, to count as a clipped lamp whose estimated light the halation spreads.\n\n"
                               "Lower values include dimmer highlights such as reflections and lit windows, and "
                               "higher values keep it to the brightest lamp cores.")));
    lampThreshold->setSubItem(true);
    body->addWidget(lampThreshold);
    auto *scatter = slider(QStringLiteral("Scatter"), 0, 4, 1, 2, {}, &Recipe::scatterAmount,
                           QStringLiteral("Scattering inside the emulsion itself, a much tighter effect than halation."));
    body->addWidget(scatter);
    body->addWidget(hairline());

    body->addWidget(toggle(
        QStringLiteral("Grain"), &Recipe::grainEnabled,
        QStringLiteral("The stock's own grain, as strong as its datasheet measures it, in each emulsion layer: "
                       "coarsest where a negative is thin. Its dye clouds or silver clumps have a real size on the "
                       "film, so the preview shows the grain the export will.")));
    body->addWidget(slider(QStringLiteral("Grain"), 0, 3, 1, 2, {}, &Recipe::grainAmount));
    body->addWidget(slider(QStringLiteral("Grain size"), 0.25, 4, 1, 2, {}, &Recipe::grainScale,
                           QStringLiteral("Larger clouds and coarser grain, as a faster emulsion has.")));
    body->addWidget(hairline());

    auto *glare = toggle(QStringLiteral("Viewing glare"), &Recipe::glareEnabled,
                         QStringLiteral("Light scattering off the print surface, which is why a real print's blacks "
                                        "are never as deep as the numbers suggest."));
    body->addWidget(glare);
    auto *glareAmount = slider(QStringLiteral("Glare"), 0, 0.4, 0.03, 3, QStringLiteral("%"), &Recipe::glareAmount);
    body->addWidget(glareAmount);
    body->addWidget(slider(QStringLiteral("Curve gamma"), 0.5, 2, 1, 2, {}, &Recipe::densityCurveGamma,
                           QStringLiteral("Development contrast of the negative itself: push and pull processing.")));

    auto *reset = new LinkButton(QStringLiteral("Reset film character"));
    connect(reset, &QPushButton::clicked, this, [this] { m_doc.resetFilmCharacter(); });
    body->addWidget(reset);

    m_refreshers.push_back([=, this] {
        const ProfilePack *film = m_doc.filmPack();
        const bool monochrome = film && film->isMonochrome();
        const bool hasCouplers = film && film->dirCouplers.has_value() && !monochrome;
        couplers->setVisible(hasCouplers);
        // Controls that do nothing for this film are hidden, not greyed: the
        // emulsion's spread with Sharpness set to Camera, and the print's
        // surface glare for a film seen on the light table (a slide, the
        // Autochrome), which has no print.
        const bool camera = m_doc.recipe().keepsCameraSharpness();
        edges->setVisible(monochrome);
        edgeWidth->setVisible(!camera);
        diffusion->setVisible(hasCouplers && film->dirCouplers->diffusionSizeUm > 0 && !camera);
        scatter->setVisible(!camera);
        const bool printed = m_doc.printsOnPaper();
        glare->setVisible(printed);
        glareAmount->setVisible(printed);
    });
}

// MARK: - Output

void Inspector::buildOutput()
{
    auto *section = new Section(QStringLiteral("Output"), {}, false);
    m_content->layout()->addWidget(section);
    QVBoxLayout *body = section->body();

    auto *space = new Choice(QStringLiteral("Colour space"));
    for (const std::string &name : m_doc.packs().outputColorSpaces())
        space->addItem(QString::fromStdString(name), QString::fromStdString(name));
    connect(space, &Choice::chosen, this,
            [this](const QVariant &v) { edit([&](Recipe &r) {
                r.outputColorSpace = v.toString().toStdString();
                r.outputColorSpaceChosen = true;
            }); });
    body->addWidget(space);

    body->addWidget(toggle(QStringLiteral("Gamut compression"), &Recipe::gamutCompress,
                           QStringLiteral("Pulls colours the film reached that the output space cannot show back "
                                          "inside it, moving chroma rather than clipping channels.")));

    auto *tiles = new ToggleRow(QStringLiteral("Render in tiles"));
    tiles->setHelp(tips::text(QStringLiteral(
        "Exports in tiles, which uses less GPU memory, so a large print still exports, but more slowly. The print is "
        "the same."),
        QStringLiteral(
        "Export and Export Selected render a still in tiles. This uses less GPU memory, so a large print exports where "
        "a whole one would run out of it, but it is slower. The print is the same either way.\n\n"
        "The setting is kept for every picture and between launches, and presets and pasted settings never change it. "
        "It is also in Settings, Export.")));
    connect(tiles, &ToggleRow::toggled, this, [this](bool on) {
        setRenderInTiles(on);
        refresh();
    });
    body->addWidget(tiles);

    m_refreshers.push_back([=, this] {
        space->setCurrent(QString::fromStdString(m_doc.recipe().outputColorSpace));
        tiles->setChecked(renderInTiles());
    });

    // every setting at once, after the last section
    auto *resetAll = new LinkButton(QStringLiteral("Reset all settings"));
    resetAll->setToolTip(tips::text(QStringLiteral(
        "Sets every setting of this picture back to how a new picture opens (Ctrl+Shift+R). Undo brings them back."),
        QStringLiteral(
        "Sets every setting of this picture back to how a new picture opens with the default film and paper (Settings, "
        "Film & Paper). That covers film, paper, every slider, lens, white balance, crop, masks and gradients "
        "(Ctrl+Shift+R). "
        "Undo brings them back.")));
    connect(resetAll, &QPushButton::clicked, this, [this] { m_doc.resetAll(); });
    auto *content = static_cast<QVBoxLayout *>(m_content->layout());
    content->addSpacing(theme::px(10));
    content->addWidget(resetAll, 0, Qt::AlignLeft);
    m_refreshers.push_back([=, this] { resetAll->setEnabled(m_doc.canCopySettings()); });
}

void Inspector::setVocabulary(Vocabulary vocabulary)
{
    m_vocabulary = vocabulary;
    refresh();
}

void Inspector::listLenses()
{
    if (m_listLenses)
        m_listLenses();
    refresh();
}
