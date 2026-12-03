#pragma once

#include <torq/TorqHeader.h>
#include <map>
#include "AiClient.h"
#include "AiWorkspace.h"

/** Experimental: Ask Torq. A sentence goes to the language model named in Settings > AI,
    which works the tools (AiWorkspace) on a copy of the file; the plan it makes is shown, and
    applied only when the user says so, as one undo step. */
namespace Ai
{
    /** The feature's name as menus and titles show it: "Ask Torq" and the puppy, Torqwave's mascot. */
    inline torq::String askName()    { return torq::String (torq::CharPointer_UTF8 ("Ask Torq \xf0\x9f\x90\xb6")); }

    /** A request made earlier in the window's conversation and what came of it, given to the model
        before the next request so a follow-up ("now louder", "undo that idea") has something to follow. */
    struct Turn
    {
        enum class Outcome { none, pending, applied, discarded };

        torq::String request, answer;
        torq::StringArray plan;             // the plan's steps, if it made one
        Outcome outcome = Outcome::none;

        /** What the model is told it answered: the start of its answer. */
        torq::String said() const;

        /** The program's note of what came of it, in brackets, sent at the head of the request that
            follows: the plan's first steps and whether the user applied it. Empty when there was no plan. */
        torq::String after() const;
    };

    /** What the model is told about the program it is in. Every request gets one line, the name
        and version. A request that asks about the program (asksAboutRelease: "what is new", a
        version, the changelog) also gets what the release brought, so the question has an answer;
        other requests don't carry it. Written by hand for each release (releaseNotesFor names the
        version it was written for; a test holds it to the build's version). */
    torq::String aboutThisRelease (bool withNotes);
    torq::String releaseNotesFor();
    bool asksAboutRelease (const torq::String& request);

    /** The model's context is small and the tools' descriptions fill much of it, so little of the
        conversation is sent: the last few turns, the start of each answer and of each plan. */
    constexpr int maxTurnsSent = 4, maxAnswerSent = 600, maxPlanStepsSent = 6;

    /** How full the model's context is, for the window to show: the last request to the server as
        the server counted it (or an estimate from its length, four characters to a token, when the
        server sent no count), the answers' tokens so far, and the model's window when the server
        tells it. */
    struct Usage
    {
        int contextTokens = 0;      // the last request and its answer: what the conversation holds now
        int answerTokens = 0;       // every answer of this request, added up
        int window = 0;             // the model's context window, or 0 when the server doesn't say
        bool estimated = false;     // contextTokens is from lengths, not the server's count
        int rounds = 0;             // requests made to the server for this one

        /** Of the window, 0 to 1, or -1 when it isn't known. */
        double share() const noexcept   { return window > 0 ? (double) contextTokens / (double) window : -1.0; }

        /** The line the window shows. */
        torq::String text() const;
    };

    /** With the context this full (of a known window), a request is sent without the earlier turns. */
    constexpr double fullEnoughToForget = 0.7;

    /** Runs the conversation on a background thread: the model's answer, the tools it calls, their
        results back to it, until it answers without a tool or runs out of rounds. What happens is
        reported on the message thread, through the callbacks, as it happens. */
    class Agent final : private torq::Thread,
                        private torq::AsyncUpdater
    {
    public:
        Agent (Settings, torq::String key, Workspace::Start, torq::String request, std::vector<Turn> earlier = {});
        ~Agent() override;

        void start();

        /** Stops the request in progress; done() follows with the error "Cancelled.". */
        void cancel();

        bool isWorking() const noexcept                   { return working; }

        /** The working copy, read after done(). */
        Workspace& getWorkspace() noexcept                { return workspace; }

        std::function<void (const torq::String& text, bool reasoning)> onText;
        std::function<void (const torq::String& tool, const torq::String& arguments, const torq::String& result)> onTool;
        std::function<void (const torq::String& answer, const torq::String& error)> onDone;
        std::function<void (const Usage&)> onUsage;      // after each answer from the server

        /** Whether a request first asks the server for the model's context window (once for each
            server and model). The tests turn it off: their made-up servers answer in a set order. */
        static bool askServerForWindow;

        /** The most rounds of tool calls in one request. */
        static constexpr int maxRounds = 60;

    private:
        struct Event
        {
            enum class Kind { text, reasoning, tool, done, usage } kind;
            torq::String a, b, c;
            Usage usage {};
        };

        void run() override;
        void handleAsyncUpdate() override;
        void post (Event);
        void count (const Reply&);          // adds an answer's tokens to the usage and reports it
        Usage usage;                        // the agent's thread only

        bool useDirectOnly = false;
        Client client;
        Workspace workspace;
        torq::String request;
        std::vector<Turn> earlier;
        std::atomic<bool> working { false };

        torq::CriticalSection lock;
        std::vector<Event> events;   // guarded by lock
    };

    //==============================================================================
    /** The Ask Torq window's content: the request, what the model is doing, the plan, and
        Apply or Discard. Made with what the plan starts from; apply is called with the finished
        working copy when the user applies it. */
    class AskPanel final : public torq::Component,
                           private torq::KeyListener
    {
    public:
        /** start makes a fresh copy of the file and rack for each request. */
        AskPanel (Settings, std::function<std::optional<Workspace::Start>()> start,
                  std::function<torq::String (Workspace&, const torq::String& request)> apply);
        ~AskPanel() override;

        void paint (torq::Graphics&) override;
        void resized() override;

        /** Applies suggestions from a review of a sequence (by their index in it), as one undo
            step; returns an error, or empty. Without it, suggestions are shown with no Apply. */
        std::function<torq::String (Workspace&, const std::vector<int>& which)> applySuggestions;

        /** Optional audition callback for previewing a proposed plan before Apply.
            Returns true while auditioning, false when stopped. */
        std::function<bool (Workspace&, bool play)> onAudition;

        /** Optional callback to open Settings > AI (shown as a button in offline command mode). */
        std::function<void()> onOpenSettings;

        /** Updates the settings (e.g. if the user configured an LLM while the window stayed open). */
        void setSettings (Settings s);
        const Settings& getSettings() const noexcept    { return settings; }
        bool isWorking() const noexcept                 { return agent != nullptr && agent->isWorking(); }

        /** What the window asks about, and an example request ("What should change?" by default). */
        void setSubject (const torq::String& prompt, const torq::String& example);

        /** The conversation so far: each finished request, its answer and what became of its plan. */
        const std::vector<Turn>& getTurns() const noexcept   { return turns; }

        /** Forgets the conversation and empties the log, as the New Chat button does. */
        void newChat();

        /** The line under the log: how full the model's context is, and what is sent. */
        torq::String getStats() const                    { return stats.getText(); }

        /** Earlier requests, as the up and down arrows walk them in the request box: back one
            (-1) or forward one (+1). Forward past the newest brings back what was being typed.
            The requests are kept while the program runs, for every Ask Torq window. */
        void recall (int direction);

        /** For the tests: the request box, and the log as shown. */
        torq::TextEditor& getRequestBox() noexcept      { return requestBox; }
        const torq::TextEditor& getLogEditor() const noexcept { return log; }
        torq::String getLog() const                     { return log.getText(); }
        void ask();

        /** For the tests: per-step checkboxes and selective Apply on the current plan. */
        int getNumPlanSteps() const noexcept            { return planChecks.size(); }
        bool isPlanStepChecked (int index) const        { return index >= 0 && index < planChecks.size() && planChecks[index]->getToggleState(); }
        void setPlanStepChecked (int index, bool checked);
        void applyCurrentPlan();

        /** For the tests, as the buttons do: the suggestions shown, Apply on one, and Apply All. */
        int getNumSuggestions() const noexcept          { return suggestionButtons.size(); }
        bool isSuggestionApplied (int index) const      { return index >= 0 && index < (int) applied.size() && applied[(size_t) index]; }
        void applySuggestion (int index);
        void applyAllSuggestions();

    private:
        void addLog (const torq::String& text, torq::Colour, int fontStyle = torq::Font::plain, float fontHeight = 13.0f);
        void finish (const torq::String& answer, const torq::String& error);
        void discard();
        void stopAudition();
        void updateBanner();
        void updateButtons();
        void showSuggestions();             // the review's suggestions as rows, each with Apply
        void showPlanSteps();               // per-step checkboxes and diffs for the current plan
        void applyChosen (const std::vector<int>&);

        Settings settings;
        std::function<std::optional<Workspace::Start>()> makeStart;
        std::function<torq::String (Workspace&, const torq::String&)> applyPlan;

        bool keyPressed (const torq::KeyPress&, torq::Component*) override;
        void showStats (const Usage*);

        torq::Label banner, prompt, stats;
        Usage lastUsage;
        int recalled = -1;                  // which earlier request the box shows, or -1
        torq::String draft;                 // what was in the box before the arrows were used
        torq::TextEditor requestBox, log;
        torq::TextButton askButton { "Ask" }, stopButton { "Stop" }, newChatButton { "New Chat" }, settingsButton { "AI Settings..." };
        torq::TextButton auditionButton { "Audition" }, applyButton { "Apply" }, discardButton { "Discard" };
        torq::TextButton applyAllButton { "Apply All" };
        torq::Component suggestionRows;
        torq::OwnedArray<torq::Label> suggestionLabels;
        torq::OwnedArray<torq::TextButton> suggestionButtons;
        torq::Viewport suggestionView;      // shows suggestionRows; gone before them
        torq::Component planRows;
        torq::OwnedArray<torq::ToggleButton> planChecks;
        torq::OwnedArray<torq::Label> planDiffLabels;
        torq::Viewport planView;            // shows planRows; gone before them
        std::vector<bool> applied;
        std::unique_ptr<Agent> agent;
        torq::String lastRequest;
        std::vector<Turn> turns;
        void settle (Turn::Outcome);        // what became of the last turn's plan, if it is still pending
        bool reasoningShown = false, answerShown = false, planReady = false, auditioning = false;

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (AskPanel)
    };

    //==============================================================================
    /** Settings > AI: the server, its key, the model, and a test. Changes are saved at once. */
    class SettingsView final : public torq::Component,
                               private torq::Thread
    {
    public:
        SettingsView (std::function<Settings()> get, std::function<void (const Settings&)> set);
        ~SettingsView() override;

        void resized() override;

        static constexpr int preferredHeight = 340;

    private:
        enum class JobKind { listModels, test, detectLocal };

        void run() override;
        void startJob (JobKind kind);
        void saveFromFields();
        void showEndpoint();            // the list, and the fields of the endpoint in use
        void addEndpoint();
        void deleteEndpoint();
        torq::String keyFor (const Settings&) const;

        std::function<Settings()> getSettings;
        std::function<void (const Settings&)> setSettings;

        torq::Label endpointLabel, nameLabel, urlLabel, keyLabel, modelLabel, keyNote, status;
        torq::Label savedNote;                       // "Saved at 07:53:12: Qwen", after each change kept
        void noteSaved (const torq::String& what);
        torq::TextEditor nameBox, urlBox, keyBox;
        torq::ComboBox endpointBox, modelBox;
        torq::TextButton addButton { "Add" }, deleteButton { "Delete" }, detectButton { "Detect Local" };
        torq::TextButton saveKeyButton { "Save Key" }, forgetKeyButton { "Forget Key" }, refreshButton { "List Models" }, testButton { "Test" };

        // The background job: listing models, a test request, or user-initiated local server detection.
        torq::CriticalSection lock;
        JobKind jobKind = JobKind::listModels;
        Settings jobSettings;
        torq::String jobKey;
        std::unique_ptr<Client> jobClient;   // guarded by lock
        torq::Component::SafePointer<SettingsView> self { this };   // made here, on the message thread

        TORQ_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (SettingsView)
    };
}
