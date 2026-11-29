#ifndef _ROSE_RML_DAILY_BOARD_H_
#define _ROSE_RML_DAILY_BOARD_H_

/**
 * UI2 daily quest board ( roadmap 2.1, doc/daily-quest-board.md ). New in UI2:
 * the classic interface has no such window ( the user's call: it would need new
 * DDS art ), and clicking a board there says so in the chat.
 *
 * Opened when the server answers a click on a board NPC ( GSV_DAILY_QUEST OPEN,
 * CDailyQuests::TakeOpenRequest ): that board's quests of the day, each with its
 * objective, its story, the level it is written for, its rewards and one
 * button -- Accept, Turn in, or nothing while it runs or once it is done. The
 * server decides every refusal and says why in the chat; the window only
 * offers. Closes with X, Escape-less like the shop ( walking away closes it ),
 * and on a zone change.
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

class RoseRmlDailyBoard {
public:
    RoseRmlDailyBoard();

    bool Initialise(Rml::Context* pContext, const std::string& strAssetDir);
    void Shutdown();
    void Update();

    bool IsOpen() const { return m_bOpen; }
    void Close();

    struct QuestVM {
        int slot;
        Rml::String kind; ///< "Hunt", "Boss", "Gather", "Explore", "PvP", "Clan"
        Rml::String kind_class; ///< a style per kind
        Rml::String title;
        Rml::String objective;
        Rml::String text;
        Rml::String level; ///< "Level 120", "Any level"
        Rml::String zuly, exp, clan, satchel; ///< "" = not paid
        Rml::String status; ///< "12 / 25", "Done: turn it in", "Turned in"
        bool can_accept;
        bool can_turn_in;
        bool done;
        bool used; ///< rows are never removed, only hidden

        bool operator==(const QuestVM& o) const {
            return slot == o.slot && kind == o.kind && kind_class == o.kind_class && title == o.title
                && objective == o.objective && text == o.text && level == o.level && zuly == o.zuly
                && exp == o.exp && clan == o.clan && satchel == o.satchel && status == o.status
                && can_accept == o.can_accept && can_turn_in == o.can_turn_in && done == o.done
                && used == o.used;
        }
        bool operator!=(const QuestVM& o) const { return !(*this == o); }
    };

private:
    void SetVisible(bool bVisible);
    void Sample();

    Rml::Context* m_pContext;
    Rml::ElementDocument* m_pDocument;
    Rml::Element* m_pPanel;
    Rml::DataModelHandle m_Model;
    bool m_bOpen;
    bool m_bVisible;
    int m_iBoard;
    short m_nZoneNO; ///< the zone the window was opened in
    unsigned m_uSampled; ///< CDailyQuests::Version last shown
    int m_iShownSeconds;

    /// --- bound to dailyboard.rml ---------------------------------------------
    Rml::String m_strTitle;
    Rml::String m_strReset;
    std::vector<QuestVM> m_Quests;
    int m_iCount;
};

#endif /// _ROSE_RML_DAILY_BOARD_H_
