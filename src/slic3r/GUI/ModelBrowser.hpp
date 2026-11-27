#pragma once

#include <string>
#include <vector>

#include <wx/panel.h>
#include <wx/string.h>

class wxChoice;
class wxTextCtrl;
class wxWebView;
class wxWebViewEvent;
class wxCommandEvent;

namespace Slic3r { namespace GUI {

// One model repository shown in the Models tab.
struct ModelSite
{
    std::string key;          // stable id stored in the app config
    wxString    name;         // label in the site picker
    std::string home_url;     // page opened when the site is picked
    std::string search_url;   // search URL, "{q}" is replaced by the url-encoded query
    std::string free_param;   // appended to search URLs in "free only" mode, may be empty
    std::string model_link;   // JS regex matching links to a single model page on this site
};

// The Models tab: a web view on the major model repositories with a free / paid filter.
// Model files the user downloads in it (direct STL/3MF/OBJ/STEP/ZIP links, Thingiverse
// "download all" zips, and "Open in PrusaSlicer/Orca/Bambu Studio/Cura" buttons) are handed
// to the Downloader, which loads them onto the plate.
//
// The free / paid filter runs in the page: each result card that links to exactly one model is
// shown or hidden by whether its text carries a price or a paid-only badge. Sites change their
// markup often, so the filter is deliberately generic rather than tied to class names, and a
// site's own free-only search parameter is added where it has one.
class ModelBrowserPanel : public wxPanel
{
public:
    enum class PriceFilter { All = 0, Free = 1, Paid = 2 };

    explicit ModelBrowserPanel(wxWindow* parent);

    static const std::vector<ModelSite>& sites();

    // Kept public so they can be unit tested without a web view.
    static bool        is_slicer_open_link(const std::string& url);
    static bool        is_model_file_link(const std::string& url);
    static std::string to_open_link(const std::string& url);
    static std::string filter_script(PriceFilter filter, const std::string& model_link_regex);

    void select_site(size_t idx);
    void search(const wxString& query);

private:
    void on_navigating(wxWebViewEvent& evt);
    void on_new_window(wxWebViewEvent& evt);
    void on_loaded(wxWebViewEvent& evt);
    void apply_filter();
    // Returns true if the URL was a model download and was handed to the Downloader.
    bool try_take_download(const wxString& url);
    const ModelSite& current_site() const;

    wxChoice*   m_site_choice{nullptr};
    wxChoice*   m_filter_choice{nullptr};
    wxTextCtrl* m_search{nullptr};
    wxWebView*  m_browser{nullptr};
    size_t      m_site{0};
    PriceFilter m_filter{PriceFilter::Free};
};

}} // namespace Slic3r::GUI
