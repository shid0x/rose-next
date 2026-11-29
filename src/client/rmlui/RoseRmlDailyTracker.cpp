#include "stdafx.h"

#include "RoseRmlDailyTracker.h"
#include "RoseRmlLayout.h"
#include "RoseRmlText.h"
#include "RoseUi2.h"

#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>

#include "../CObjUSER.h"
#include "../Game.h"
#include "../System/CGame.h"
#include "../dailyquests.h"

#include "rose/common/log.h"

#include <math.h>

namespace {
const unsigned long kResampleMS = 1000; ///< a materials count changes with no packet
}

RoseRmlDailyTracker::RoseRmlDailyTracker():
    m_pContext(NULL),
    m_pDocument(NULL),
    m_pPanel(NULL),
    m_bVisible(false),
    m_uSampled(0),
    m_dwSampledAt(0) {}

bool
RoseRmlDailyTracker::Initialise(Rml::Context* pContext, const std::string& strAssetDir) {
    if (pContext == NULL)
        return false;
    m_pContext = pContext;

    Rml::DataModelConstructor constructor = pContext->CreateDataModel("dailytracker");
    if (!constructor)
        return false;
    if (auto row = constructor.RegisterStruct<RowVM>()) {
        row.RegisterMember("title", &RowVM::title);
        row.RegisterMember("line", &RowVM::line);
        row.RegisterMember("ready", &RowVM::ready);
        row.RegisterMember("used", &RowVM::used);
    }
    constructor.RegisterArray<std::vector<RowVM>>();
    constructor.Bind("rows", &m_Rows);
    m_Model = constructor.GetModelHandle();

    const std::string strDoc = strAssetDir + "dailytracker.rml";
    m_pDocument = pContext->LoadDocument(strDoc.c_str());
    if (m_pDocument == NULL) {
        LOG_WARN("[rmlui] could not load daily tracker document '{}'", strDoc.c_str());
        return false;
    }
    m_pPanel = m_pDocument->GetElementById("dailytracker");
    RoseRmlLayout::Track(m_pPanel, "dailytracker");
    LOG_INFO("[rmlui] daily tracker document loaded");
    return true;
}

void
RoseRmlDailyTracker::Shutdown() {
    m_pDocument = NULL;
    m_pContext = NULL;
    m_pPanel = NULL;
    m_bVisible = false;
}

void
RoseRmlDailyTracker::SetVisible(bool bVisible) {
    if (m_pDocument == NULL || bVisible == m_bVisible)
        return;
    m_bVisible = bVisible;
    if (bVisible)
        m_pDocument->Show();
    else
        m_pDocument->Hide();
}

void
RoseRmlDailyTracker::PlaceDefault() {
    /// Under the zone timers when they show, else under the minimap, right-aligned
    /// with it -- only while no position is set ( dragged, saved or reset ).
    if (m_pPanel == NULL || m_pPanel->GetLocalProperty(Rml::PropertyId::Left) != NULL)
        return;
    const Rml::Vector2f size = m_pPanel->GetBox().GetSize(Rml::BoxArea::Border);
    if (size.x <= 0.0f)
        return; /// not laid out yet

    const Rml::Vector2i view = m_pContext->GetDimensions();
    const float fScale = RoseRmlLayout::GetScaleRatio();
    const float fGap = 3.0f * fScale;
    float fLeft = (float)view.x - size.x - fGap;
    float fTop = 240.0f * fScale;
    const char* kAnchors[] = {"timers", "minimap"};
    bool bPlaced = false;
    for (int a = 0; a < 2 && !bPlaced; ++a) {
        for (int i = 0; i < m_pContext->GetNumDocuments(); ++i) {
            Rml::ElementDocument* pDoc = m_pContext->GetDocument(i);
            Rml::Element* pEl = (pDoc != NULL && pDoc->IsVisible()) ? pDoc->GetElementById(kAnchors[a]) : NULL;
            if (pEl == NULL)
                continue;
            const Rml::Vector2f pos = pEl->GetAbsoluteOffset(Rml::BoxArea::Border);
            const Rml::Vector2f sz = pEl->GetBox().GetSize(Rml::BoxArea::Border);
            if (sz.x <= 0.0f)
                continue;
            fLeft = pos.x + sz.x - size.x;
            fTop = pos.y + sz.y + fGap;
            bPlaced = true;
            break;
        }
    }
    m_pPanel->SetProperty(Rml::PropertyId::Left, Rml::Property(floorf(fLeft > 0.0f ? fLeft : 0.0f), Rml::Unit::PX));
    m_pPanel->SetProperty(Rml::PropertyId::Top, Rml::Property(floorf(fTop), Rml::Unit::PX));
}

void
RoseRmlDailyTracker::Update() {
    if (m_pDocument == NULL)
        return;

    CDailyQuests& daily = CDailyQuests::Instance();
    const bool bInWorld = RoseUi2::IsActive() && g_pAVATAR != NULL
        && CGame::GetInstance().GetCurrStateID() == CGame::GS_MAIN;
    bool bAny = false;
    if (bInWorld) {
        for (const CDailyQuests::Quest& q: daily.Quests())
            bAny = bAny || q.Held();
    }
    SetVisible(bAny);
    if (!m_bVisible)
        return;

    const unsigned long dwNow = ::GetTickCount();
    if (m_uSampled != daily.Version() || dwNow - m_dwSampledAt >= kResampleMS) {
        m_uSampled = daily.Version();
        m_dwSampledAt = dwNow;

        std::vector<RowVM> rows = m_Rows;
        size_t n = 0;
        for (const CDailyQuests::Quest& q: daily.Quests()) {
            if (!q.Held())
                continue;
            if (rows.size() <= n)
                rows.resize(n + 1);
            RowVM& row = rows[n++];
            std::string line = daily.ProgressLine(q);
            if (line.compare(0, 8, "[Daily] ") == 0)
                line = line.substr(8);
            row.title = RoseRmlText::FromGame(q.title.c_str());
            row.line = RoseRmlText::FromGame(line.c_str());
            row.ready = q.state == DAILY_STATE_READY || (q.state == DAILY_STATE_TAKEN && daily.CarriesEnough(q));
            row.used = true;
        }
        for (size_t i = n; i < rows.size(); ++i) {
            rows[i].title.clear();
            rows[i].line.clear();
            rows[i].ready = false;
            rows[i].used = false;
        }
        if (rows != m_Rows) {
            m_Rows.swap(rows);
            m_Model.DirtyVariable("rows");
        }
    }

    PlaceDefault();
    const Rml::Vector2i view = m_pContext->GetDimensions();
    RoseRmlLayout::Clamp(m_pPanel, view.x, view.y);
}
