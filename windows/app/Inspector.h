#pragma once

#include <QPointer>

#include <map>

#include "Vocabulary.h"
#include "LensSimulation.h"
#include "PanelChanges.h"
#include "PsfAtlas.h"

#include <QScrollArea>

#include <array>

#include <functional>
#include <vector>

class Document;
class Section;
class ParamSlider;
class ToggleRow;
class TrimRow;
class Choice;
class StockPicker;
class Segmented;
class LinkButton;
class QLabel;
struct Recipe;

class QVBoxLayout;

// The controls beside the picture (InspectorView): sections for the film
// and paper, the negative's exposure, the print, shadows and highlights,
// colour, the film's character and the output. Every control shows the
// document's state and changes it; the document says when it changed.
class LensBrowser;

class Inspector : public QScrollArea
{
    Q_OBJECT
public:
    explicit Inspector(Document &document, QWidget *parent = nullptr);

    Vocabulary vocabulary() const { return m_vocabulary; }
    // Control names, chosen in Settings: the sliders named again.
    void setVocabulary(Vocabulary vocabulary);
    // The films Settings leaves in the Film menu changed: listed again.
    void listFilms() { refresh(); }
    // Settings changed Render in tiles: its switch shown again.
    void showExportSettings() { refresh(); }
    // Settings turned an experiment on or off: its controls shown or hidden.
    void showExperiments() { refresh(); }
    // Settings changed the lens list (base lenses of every format, the lens
    // cache): the Optical profile menu listed again.
    void listLenses();

private:
    // the film format the lens follows: a glass plate's size, else Film format
    std::string filmFormatKey(const Recipe &r);
    // each focus mask's row in the Lens panel, to scroll to (Document::revealFocusMask)
    std::map<std::string, QPointer<QWidget>> m_focusMaskRows;
    void refresh();
    void showChangeCounts();
    // what the sections' counts compare the picture's settings with
    PanelReference panelReference();
    Look currentLook();
    // a click on a section's count: that section's settings back to `reference`
    void resetPanel(InspectorPanel panel);
    void edit(const std::function<void(Recipe &)> &change);

    // A slider presented by a ControlSpec, stored as the physical value.
    struct SpecBinding {
        ParamSlider *slider;
        std::function<ControlSpec()> spec;
        std::function<double()> physical;
        std::function<void(double)> setPhysical;
        std::function<double()> defaultPhysical;
    };
    ParamSlider *specSlider(const std::function<ControlSpec()> &spec, std::function<double()> physical,
                            std::function<void(double)> setPhysical,
                            std::function<double()> defaultPhysical = [] { return 0.0; });
    // A plain slider on a recipe value.
    ParamSlider *slider(const QString &title, double low, double high, double defaultValue, int decimals,
                        const QString &unit, double Recipe::*value, const QString &help = {});
    ToggleRow *toggle(const QString &title, bool Recipe::*value, const QString &help = {});

    void buildCrop();
    void buildLens();
    void buildFocusMasks(QVBoxLayout *body);
    std::function<void()> brushControls(QLayout *layout, const std::string &id);
    // a focus mask's Range (colour and/or lightness): its controls in the
    // mask's row, and what brings them up to date
    std::function<void()> rangeControls(QLayout *layout, const std::string &id);
    // A line under a lens slider: what it does to the chosen lens now, in
    // physical terms (empty where there is nothing to show). With no member:
    // the lens's sharpness in focus as verdict, value and detail lines,
    // separated by tabs.
    QString lensNote(double LensSimulation::*member, const PsfInfo &profile) const;
    void buildStocks();
    void buildExposure();
    void buildGradients();
    void buildPrint();
    void buildShadowsHighlights();
    void buildColour();
    void buildMasks();
    void buildEffects();
    void buildFilmCharacter();
    void buildOutput();

    Document &m_doc;
    Vocabulary m_vocabulary = Vocabulary::Photographic;
    QWidget *m_content;
    std::vector<SpecBinding> m_specs;
    std::vector<std::function<void()>> m_refreshers;    // each control's own
    std::array<Section *, kPanelCount> m_panels{};      // in InspectorPanel's order
    // The lens the chosen optical profile opens with (buildLens).
    std::function<LensSimulation(const Recipe &)> m_lensStart;
    // "⚠ The lens … was not made for …": the yellow note under the film's
    // format when the lens does not fit the film; empty when it fits or no lens
    std::function<QString(const Recipe &)> m_lensMisfit;
    // The lens catalogue read again and the Optical profile menu listed (buildLens).
    std::function<void()> m_listLenses;
    // The Lens Browser (LensBrowser.h), made when first opened.
    QPointer<LensBrowser> m_lensBrowser;
};
