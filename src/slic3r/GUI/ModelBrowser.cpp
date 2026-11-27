// Before any wx header, which defines its own _().
#include "I18N.hpp"
#include "ModelBrowser.hpp"

#include <functional>
#include <regex>

#include <boost/algorithm/string/predicate.hpp>
#include <boost/log/trivial.hpp>
#include <nlohmann/json.hpp>

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/sizer.h>
#include <wx/textctrl.h>
#include <wx/webview.h>

#include "GUI.hpp"
#include "GUI_App.hpp"
#include "libslic3r/AppConfig.hpp"
#include "slic3r/Utils/Http.hpp"
#include "Widgets/WebView.hpp"

namespace Slic3r { namespace GUI {

static const char* CONFIG_SECTION = "model_browser";

const std::vector<ModelSite>& ModelBrowserPanel::sites()
{
    // Sites that are free-only (Thingiverse, MakerWorld's main library) still get the in-page
    // filter, which then simply finds nothing to hide.
    static const std::vector<ModelSite> list = {
        {"printables", "Printables", "https://www.printables.com/model",
         "https://www.printables.com/search/models?q={q}", "", R"(/model/\d+)"},
        {"makerworld", "MakerWorld", "https://makerworld.com/en",
         "https://makerworld.com/en/search/models?keyword={q}", "", R"(/models/\d+)"},
        {"thingiverse", "Thingiverse", "https://www.thingiverse.com",
         "https://www.thingiverse.com/search?q={q}&type=things", "", R"(/thing:\d+)"},
        {"cults3d", "Cults3D", "https://cults3d.com/en",
         "https://cults3d.com/en/search?q={q}", "&only_free=true", R"(/3d-model/[^/?#]+/[^/?#]+)"},
        {"thangs", "Thangs", "https://thangs.com",
         "https://thangs.com/search/{q}?scope=all", "", R"(/3d-model/[^/?#]+)"},
        {"myminifactory", "MyMiniFactory", "https://www.myminifactory.com",
         "https://www.myminifactory.com/search/?query={q}", "", R"(/object/[^/?#]+)"},
    };
    return list;
}

bool ModelBrowserPanel::is_slicer_open_link(const std::string& url)
{
    static const std::regex re(R"(^(orcaslicer|prusaslicer|bambustudio|cura)://open/?\?file=|^bambustudioopen://)", std::regex::icase);
    return std::regex_search(url, re);
}

bool ModelBrowserPanel::is_model_file_link(const std::string& url)
{
    if (!boost::istarts_with(url, "http://") && !boost::istarts_with(url, "https://"))
        return false;
    std::string path = url.substr(0, url.find_first_of("?#"));
    static const std::regex ext(R"(\.(stl|3mf|obj|step|stp|amf|zip)$)", std::regex::icase);
    // Thingiverse's "Download all files" link has no extension.
    static const std::regex tv_zip(R"(thingiverse\.com/thing:\d+/zip$)", std::regex::icase);
    return std::regex_search(path, ext) || std::regex_search(path, tv_zip);
}

std::string ModelBrowserPanel::to_open_link(const std::string& url)
{
    // The Downloader url-decodes what follows "file=", so encode it once here.
    return "orcaslicer://open?file=" + Http::url_encode(url);
}

std::string ModelBrowserPanel::filter_script(PriceFilter filter, const std::string& model_link_regex)
{
    const char* mode = filter == PriceFilter::Free ? "free" : filter == PriceFilter::Paid ? "paid" : "all";
    // A card is the largest ancestor of a model link that links to that one model only. It is
    // paid when its text shows a price or a paid-only badge.
    static const char* body = R"JS(
(function (mode, linkSrc) {
  var S = window.__orcaModelFilter = window.__orcaModelFilter || {};
  S.mode = mode;
  S.re = new RegExp(linkSrc);
  var PAID = /[$\u20ac\u00a3]\s?\d|\d[\d.,]*\s?((USD|EUR|GBP)\b|\u20ac)|(Buy now|Add to cart|Premium|Exclusive|Club only|Members only)|\b(Tribe|Store)\b/i;
  function key(a) { var m = (a.getAttribute('href') || '').match(S.re); return m ? m[0] : null; }
  function card(a, k) {
    var el = a;
    while (el.parentElement && el.parentElement !== document.body) {
      var p = el.parentElement, links = p.querySelectorAll('a[href]'), other = false;
      for (var i = 0; i < links.length; i++) { var k2 = key(links[i]); if (k2 && k2 !== k) { other = true; break; } }
      if (other) break;
      el = p;
    }
    return el;
  }
  S.apply = function () {
    var links = document.querySelectorAll('a[href]'), seen = new Set(), hidden = 0;
    for (var i = 0; i < links.length; i++) {
      var k = key(links[i]);
      if (!k || seen.has(k)) continue;
      seen.add(k);
      var c = card(links[i], k);
      if (c === document.documentElement || c.contains(document.querySelector('main')) ) continue;
      var cls = PAID.test(c.innerText || '') ? 'paid' : 'free';
      var show = S.mode === 'all' || S.mode === cls;
      c.style.display = show ? '' : 'none';
      if (!show) hidden++;
    }
    return hidden;
  };
  if (!S.observer) {
    var t = null;
    S.observer = new MutationObserver(function () { clearTimeout(t); t = setTimeout(S.apply, 300); });
    S.observer.observe(document.documentElement, { childList: true, subtree: true });
  }
  return S.apply();
})()
)JS";
    std::string script(body);
    // Fill the two arguments as JSON string literals so any character in them is safe.
    const std::string args = nlohmann::json(mode).dump() + ", " + nlohmann::json(model_link_regex).dump();
    script.replace(script.rfind("})()"), 4, "})(" + args + ")");
    return script;
}

ModelBrowserPanel::ModelBrowserPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    AppConfig* cfg = wxGetApp().app_config;
    const std::string saved_site   = cfg->get(CONFIG_SECTION, "site");
    const std::string saved_filter = cfg->get(CONFIG_SECTION, "price_filter");
    for (size_t i = 0; i < sites().size(); ++i)
        if (sites()[i].key == saved_site)
            m_site = i;
    if (saved_filter == "all")
        m_filter = PriceFilter::All;
    else if (saved_filter == "paid")
        m_filter = PriceFilter::Paid;

    auto* bar = new wxBoxSizer(wxHORIZONTAL);
    auto  add_button = [this, bar](const wxString& label, const wxString& tip, std::function<void()> fn) {
        auto* b = new wxButton(this, wxID_ANY, label, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        b->SetToolTip(tip);
        b->Bind(wxEVT_BUTTON, [fn](wxCommandEvent&) { fn(); });
        bar->Add(b, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    };
    add_button(wxString::FromUTF8(u8"\u2190"), _L("Back"), [this] { if (m_browser && m_browser->CanGoBack()) m_browser->GoBack(); });
    add_button(wxString::FromUTF8(u8"\u2192"), _L("Forward"), [this] { if (m_browser && m_browser->CanGoForward()) m_browser->GoForward(); });
    add_button(wxString::FromUTF8(u8"\u21bb"), _L("Refresh"), [this] { if (m_browser) m_browser->Reload(); });

    wxArrayString names;
    for (const ModelSite& s : sites())
        names.Add(s.name);
    m_site_choice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, names);
    m_site_choice->SetSelection(int(m_site));
    m_site_choice->Bind(wxEVT_CHOICE, [this](wxCommandEvent& e) { select_site(size_t(e.GetSelection())); });
    bar->Add(m_site_choice, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, FromDIP(8));

    m_search = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(FromDIP(320), -1), wxTE_PROCESS_ENTER);
    m_search->SetHint(_L("Search models"));
    m_search->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { search(m_search->GetValue()); });
    bar->Add(m_search, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(4));
    add_button(_L("Search"), _L("Search the selected site"), [this] { search(m_search->GetValue()); });

    wxArrayString filters;
    filters.Add(_L("All models"));
    filters.Add(_L("Free only"));
    filters.Add(_L("Paid only"));
    m_filter_choice = new wxChoice(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, filters);
    m_filter_choice->SetSelection(int(m_filter));
    m_filter_choice->SetToolTip(_L("Hide results by price. Files you download here open on the plate."));
    m_filter_choice->Bind(wxEVT_CHOICE, [this](wxCommandEvent& e) {
        m_filter = PriceFilter(e.GetSelection());
        static const char* names[] = {"all", "free", "paid"};
        wxGetApp().app_config->set(CONFIG_SECTION, "price_filter", names[e.GetSelection()]);
        apply_filter();
    });
    bar->Add(m_filter_choice, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(8));

    auto* main = new wxBoxSizer(wxVERTICAL);
    main->Add(bar, 0, wxEXPAND | wxALL, FromDIP(6));

    m_browser = WebView::CreateWebView(this, wxEmptyString);
    if (m_browser == nullptr) {
        BOOST_LOG_TRIVIAL(error) << "ModelBrowserPanel: could not create web view";
        SetSizer(main);
        return;
    }
    m_browser->Bind(wxEVT_WEBVIEW_NAVIGATING, &ModelBrowserPanel::on_navigating, this);
    m_browser->Bind(wxEVT_WEBVIEW_NEWWINDOW, &ModelBrowserPanel::on_new_window, this);
    m_browser->Bind(wxEVT_WEBVIEW_LOADED, &ModelBrowserPanel::on_loaded, this);
    main->Add(m_browser, 1, wxEXPAND);
    SetSizer(main);
    Layout();

    select_site(m_site);
}

const ModelSite& ModelBrowserPanel::current_site() const { return sites()[m_site]; }

void ModelBrowserPanel::select_site(size_t idx)
{
    if (idx >= sites().size())
        return;
    m_site = idx;
    wxGetApp().app_config->set(CONFIG_SECTION, "site", current_site().key);
    if (!m_search->GetValue().IsEmpty())
        search(m_search->GetValue());
    else if (m_browser)
        WebView::LoadUrl(m_browser, wxString::FromUTF8(current_site().home_url));
}

void ModelBrowserPanel::search(const wxString& query)
{
    if (!m_browser)
        return;
    const ModelSite& s = current_site();
    if (query.IsEmpty()) {
        WebView::LoadUrl(m_browser, wxString::FromUTF8(s.home_url));
        return;
    }
    std::string url = s.search_url;
    url.replace(url.find("{q}"), 3, Http::url_encode(into_u8(query)));
    if (m_filter == PriceFilter::Free)
        url += s.free_param;
    WebView::LoadUrl(m_browser, wxString::FromUTF8(url));
}

bool ModelBrowserPanel::try_take_download(const wxString& url)
{
    const std::string u = into_u8(url);
    std::string open_link;
    if (is_slicer_open_link(u))
        open_link = u;
    else if (is_model_file_link(u))
        open_link = to_open_link(u);
    else
        return false;
    BOOST_LOG_TRIVIAL(info) << "ModelBrowserPanel: opening model " << into_u8(WebView::RedactUrl(url));
    wxGetApp().start_download(open_link);
    return true;
}

void ModelBrowserPanel::on_navigating(wxWebViewEvent& evt)
{
    if (try_take_download(evt.GetURL()))
        evt.Veto();
}

void ModelBrowserPanel::on_new_window(wxWebViewEvent& evt)
{
    // Keep everything in this one view: downloads go to the plate, other links open here.
    evt.Veto();
    if (!try_take_download(evt.GetURL()))
        WebView::LoadUrl(m_browser, evt.GetURL());
}

void ModelBrowserPanel::on_loaded(wxWebViewEvent& evt)
{
    apply_filter();
    evt.Skip();
}

void ModelBrowserPanel::apply_filter()
{
    if (m_browser)
        WebView::RunScript(m_browser, wxString::FromUTF8(filter_script(m_filter, current_site().model_link)));
}

}} // namespace Slic3r::GUI
