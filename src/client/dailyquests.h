#pragma once

#include <string>
#include <vector>

/// The daily quest boards, as this client knows them (roadmap 2.1, doc/daily-quest-board.md).
///
/// The server owns everything: it rolls each day's quests, counts progress and pays. It sends
/// the whole day at login and again after midnight (GSV_DAILY_QUEST: RESET, then one QUEST
/// per quest with this player's state), a STATE when a quest of ours changes, and OPEN when
/// we clicked a board (LIST_NPC row DAILY_BOARD_NPC: CObjMOB::Check_EVENT asks instead of
/// running a dialog). This cache is what the UI2 board window (RoseRmlDailyBoard), the
/// journal's "Daily" list (RoseRmlQuestJournal) and the board's overhead "!" / "?" read.
/// It is not cleared on a zone change: the server does not re-send it then.
class CDailyQuests {
public:
    struct Quest {
        int board = 0, slot = 0;
        int kind = 0, state = 0;
        int progress = 0, count = 0;
        int zone = 0; // where the objective is (0: anywhere)
        int targetType = 0, target = 0;
        int level = 0; // 0: the player's own
        int zuly = 0;
        long long exp = 0;
        int clanPoints = 0;
        int satchel = 0; // LIST_USEITEM row
        int boardZone = 0;
        std::string title, text; // game code page

        bool Held() const;
    };

    static CDailyQuests& Instance();

    // --- from the packets (Recv_gsv_DAILY_QUEST)
    void Reset(int iDay, int iResetSeconds);
    void SetQuest(const Quest& q);
    void SetState(int iBoard, int iSlot, int iState, int iProgress);
    void RequestOpen(int iBoard, int iResetSeconds);

    /// The UI's side: a board the server said to open (once), -1 none.
    int TakeOpenRequest();
    /// The board NPC last clicked (client object index): the window acts at it.
    void SetClickedBoard(int iClientNpc) { m_iBoardNpc = iClientNpc; }
    int ClickedBoard() const { return m_iBoardNpc; }

    const std::vector<Quest>& Quests() const { return m_Quests; }
    const Quest* Find(int iBoard, int iSlot) const;
    /// Bumped on every change: views resample when it moves.
    unsigned Version() const { return m_uVersion; }
    int SecondsToReset() const;

    /// The objective in a line ("Defeat 25 Grey Wolves in Breezy Hills"), game code page.
    std::string Objective(const Quest& q) const;
    /// Progress in a line ("12 / 25"), a held quest only. For materials, what the bag holds.
    std::string Progress(const Quest& q) const;
    /// A held quest in a line for the tracker and the chat: "Grey Wolf 12 / 25",
    /// "Find Pony: not found yet", "Iron Thread 4 / 10 carried", "Done: turn it in".
    std::string ProgressLine(const Quest& q) const;
    /// What is due for a BRING quest: the bag holds enough.
    bool CarriesEnough(const Quest& q) const;
    /// The overhead mark of the board in this zone: 0 none, 1 "!" (a quest to take), 3 "?"
    /// (one to turn in here).
    int BoardSignal(short nZoneNO) const;

    void Forget();

private:
    CDailyQuests();

    std::vector<Quest> m_Quests; // by board, then slot
    int m_iDay;
    unsigned long m_dwResetAt; // tick
    int m_iOpenRequest;
    int m_iBoardNpc;
    unsigned m_uVersion;
};
