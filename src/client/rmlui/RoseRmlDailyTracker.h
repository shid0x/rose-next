#ifndef _ROSE_RML_DAILY_TRACKER_H_
#define _ROSE_RML_DAILY_TRACKER_H_

/**
 * UI2 daily quest tracker ( roadmap 2.1, doc/daily-quest-board.md ): the daily
 * quests you hold, on screen, each with its progress -- "Grey Wolf 12 / 25",
 * "Iron Thread 4 / 10 carried", "Done: turn it in at the quest board of Junon
 * Polis". Shown only while you hold one. Reads CDailyQuests; the server's STATE
 * packets move it. Placed under the zone timers ( or the minimap ) the first
 * time, movable ( the whole panel is the handle ) and saved. New in UI2: the
 * classic interface has no tracker ( the boards are UI2 only ).
 */

#include <RmlUi/Core/DataModelHandle.h>
#include <RmlUi/Core/Types.h>

#include <string>
#include <vector>

namespace Rml {
class Context;
class Element;
class ElementDocument;
} // namespace Rml

class RoseRmlDailyTracker {
public:
    RoseRmlDailyTracker();

    bool Initialise(Rml::Context* pContext, const std::string& strAssetDir);
    void Shutdown();
    void Update();

    struct RowVM {
        Rml::String title;
        Rml::String line;
        bool ready;
        bool used; ///< rows are never removed, only hidden

        bool operator==(const RowVM& o) const {
            return title == o.title && line == o.line && ready == o.ready && used == o.used;
        }
        bool operator!=(const RowVM& o) const { return !(*this == o); }
    };

private:
    void SetVisible(bool bVisible);
    void PlaceDefault();

    Rml::Context* m_pContext;
    Rml::ElementDocument* m_pDocument;
    Rml::Element* m_pPanel;
    Rml::DataModelHandle m_Model;
    bool m_bVisible;
    unsigned m_uSampled;
    unsigned long m_dwSampledAt;

    /// --- bound to dailytracker.rml -------------------------------------------
    std::vector<RowVM> m_Rows;
};

#endif /// _ROSE_RML_DAILY_TRACKER_H_
