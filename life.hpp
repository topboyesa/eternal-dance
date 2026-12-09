// life.hpp - the rules of one life: birth, school, work, love, family, random events, death.
//
// Nothing in here reads input, prints, or draws. A Life plays out one year at a time and
// stops whenever the player has to decide something; the game shows the choice and hands
// the answer back with choose(). Because the rules stand alone, the graphical game, a text
// version, a test, or a future multiplayer server can all run exactly the same lives.
//
// The same seed and the same choices always give the same life.
//
// Country numbers are rough, illustrative approximations, not statistics.

#pragma once

#include <algorithm>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace life {

using std::string;

// ------------------------------------------------------------------ data ---
struct Country {
    string name;
    int wealth;   // 1 (poor) .. 5 (rich)
    int lifeExp;  // typical life expectancy
    int school;   // school access, 0..100
    int health;   // healthcare quality, 0..100
};

inline const std::vector<Country> kCountries = {
    {"Niger", 1, 62, 40, 30},        {"Afghanistan", 1, 63, 45, 30},
    {"Ethiopia", 1, 66, 60, 40},     {"Nigeria", 2, 54, 60, 40},
    {"Kenya", 2, 67, 75, 55},        {"India", 2, 70, 80, 55},
    {"Bangladesh", 2, 72, 75, 55},   {"Egypt", 2, 72, 82, 60},
    {"Philippines", 2, 71, 80, 58},  {"South Africa", 3, 64, 85, 55},
    {"Indonesia", 3, 71, 85, 60},    {"Mexico", 3, 75, 85, 68},
    {"Brazil", 3, 75, 85, 70},       {"Colombia", 3, 77, 85, 70},
    {"China", 3, 78, 92, 75},        {"United States", 5, 79, 95, 80},
    {"Germany", 5, 81, 98, 92},      {"Australia", 5, 83, 98, 92},
    {"Norway", 5, 83, 99, 95},       {"Japan", 5, 84, 98, 95},
};

inline const char* const kJobs[4][4] = {
    {"subsistence farmer", "street vendor", "day laborer", "domestic worker"},
    {"shop assistant", "driver", "factory worker", "tailor"},
    {"teacher", "nurse", "technician", "office clerk"},
    {"engineer", "doctor", "lawyer", "scientist"},
};
inline const char* const kEduNames[4] = {"no schooling", "primary school", "secondary school", "university"};

// ---------------------------------------------------------------- person ---
struct Person {
    int age = 0;
    int health = 70, smarts = 50, happy = 60;
    int money = 0;
    int edu = 0;          // index into kEduNames
    int workStart = 99;   // the age this person starts working
    int kids = 0;
    bool married = false, retired = false, alive = true;
    string job = "none";
    int jobTier = 0;      // row of kJobs
};

// One line of the life story. The tone lets the game colour good and bad news.
enum class Tone { Neutral, Good, Bad };
struct Entry {
    int age;
    string text;
    Tone tone;
};

// A decision the player has to make before the year can go on.
struct Choice {
    string question;
    std::vector<string> options;
};

inline int clampi(int v, int lo = 0, int hi = 100) { return std::max(lo, std::min(hi, v)); }

inline string withArticle(const string& noun) {
    return (string("aeiou").find(noun[0]) != string::npos ? "an " : "a ") + noun;
}

// ------------------------------------------------------------------ life ---
class Life {
public:
    explicit Life(unsigned seed) : seed_(seed) {
        rng_.seed(seed);
        birth();
    }

    // Start the next year and play it until it ends or a choice is needed.
    // Does nothing while a choice is waiting or once the life is over.
    void nextYear() {
        if (waiting() || over()) return;
        p_.age++;
        step_ = 0;
        run();
    }

    // Answer the waiting choice (0 = first option) and play on to the end of the year.
    void choose(int option) {
        if (!waiting()) return;
        Ask what = asking_;
        asking_ = Ask::None;
        resolve(what, clampi(option, 0, (int)choice_.options.size() - 1));
        run();
    }

    bool waiting() const { return asking_ != Ask::None; }
    bool over() const { return !p_.alive; }
    const Choice& choice() const { return choice_; }

    unsigned seed() const { return seed_; }
    const Person& person() const { return p_; }
    const Country& country() const { return c_; }
    int parentIncome() const { return parentIncome_; }
    const string& mother() const { return mother_; }
    const string& father() const { return father_; }
    const string& causeOfDeath() const { return cause_; }
    const std::vector<Entry>& story() const { return story_; }

    int score() const {
        return p_.happy / 2 + std::min(30, std::max(-10, p_.money / 4)) + p_.edu * 4 +
               (p_.married ? 8 : 0) + p_.kids * 3 + std::min(p_.age, 90) / 3;
    }

private:
    enum class Ask { None, School, Secondary, University, Love, Business };

    // The parts of a year, in the order they happen.
    enum Step { kSchool, kSecondary, kUniversity, kJob, kLove, kFamily, kWork, kEvents, kAging, kDeath, kYearOver };

    // Random numbers. Keep the order of these calls unchanged, or old seeds give new lives.
    int roll(int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng_); }
    bool pct(int p) { return roll(1, 100) <= p; }
    bool permille(int p) { return roll(1, 1000) <= p; }

    void say(const string& text, Tone tone = Tone::Neutral) { story_.push_back({p_.age, text, tone}); }

    // Pause the year until the player answers with choose().
    void ask(Ask what, const string& question, std::vector<string> options) {
        asking_ = what;
        choice_ = {question, std::move(options)};
    }

    // Play the rest of the current year, stopping early if a step asks a question.
    void run() {
        while (step_ < kYearOver && !waiting()) {
            switch (step_++) {
                case kSchool:     if (p_.age == 6) startSchool(); break;
                case kSecondary:  if (p_.age == 13) secondarySchool(); break;
                case kUniversity: if (p_.age == 18) afterSecondary(); break;
                case kJob:        if (p_.age == p_.workStart) pickJob(); break;
                case kLove:       love(); break;
                case kFamily:     family(); break;
                case kWork:       workYear(); break;
                case kEvents:     randomEvents(); break;
                case kAging:      aging(); break;
                case kDeath:      if (dies()) p_.alive = false; break;
            }
        }
    }

    // What happens after each answer (option 0 is the first button).
    void resolve(Ask what, int c) {
        switch (what) {
            case Ask::School:
                if (c == 0) {
                    p_.edu = 1;
                    p_.smarts = clampi(p_.smarts + 5);
                    say("You start primary school.", Tone::Good);
                    p_.workStart = 15;
                } else {
                    say("You start working early. Money is tight.");
                    p_.money += c_.wealth;
                    p_.workStart = 12;
                }
                break;
            case Ask::Secondary:
                if (c == 0) {
                    p_.edu = 2;
                    p_.smarts = clampi(p_.smarts + 5);
                    say("You enroll in secondary school.", Tone::Good);
                    p_.workStart = 18;
                } else {
                    say("You decide school is not for you.");
                }
                break;
            case Ask::University:
                if (c == 0) {
                    p_.edu = 3;
                    p_.workStart = 22;
                    p_.money -= c_.wealth * 4;
                    p_.smarts = clampi(p_.smarts + 8);
                    say("You begin university.", Tone::Good);
                } else {
                    say("You choose to start earning right away.");
                }
                break;
            case Ask::Love:
                if (c == 0) {
                    if (pct(75)) {
                        p_.married = true;
                        p_.happy = clampi(p_.happy + 12);
                        say("They say yes! You get married.", Tone::Good);
                    } else {
                        p_.happy = clampi(p_.happy - 8);
                        say("They say no. It hurts.", Tone::Bad);
                    }
                }
                break;
            case Ask::Business:
                if (c == 0) {
                    if (pct(45)) {
                        int gain = roll(10, 30) * c_.wealth;
                        p_.money += gain;
                        p_.happy = clampi(p_.happy + 8);
                        say("It pays off! +" + std::to_string(gain) + " savings.", Tone::Good);
                    } else {
                        int loss = roll(8, 20) * c_.wealth;
                        p_.money -= loss;
                        p_.happy = clampi(p_.happy - 8);
                        say("It fails. -" + std::to_string(loss) + " savings.", Tone::Bad);
                    }
                }
                break;
            case Ask::None:
                break;
        }
    }

    // -------------------------------------------------------------- stages ---
    void birth() {
        c_ = kCountries[roll(0, (int)kCountries.size() - 1)];
        parentIncome_ = clampi(c_.wealth + roll(-1, 1), 1, 5);
        int parentEdu = clampi(roll(0, 3) + (c_.wealth >= 4 ? 1 : 0) - (c_.wealth == 1 ? 1 : 0), 0, 3);
        mother_ = kJobs[parentEdu][roll(0, 3)];
        int fatherEdu = clampi(parentEdu + roll(-1, 1), 0, 3);
        father_ = kJobs[fatherEdu][roll(0, 3)];

        p_.health = clampi(45 + c_.health / 4 + roll(-10, 10));
        p_.smarts = roll(30, 90);
        p_.happy = clampi(50 + roll(-10, 20) + parentIncome_ * 2);
        p_.money = 0;
    }

    void startSchool() {
        bool canGo = pct(c_.school + (parentIncome_ - 3) * 5);
        if (!canGo) {
            say("There is no school you can reach or afford. You work to help your family.", Tone::Bad);
            p_.workStart = 12;
            return;
        }
        ask(Ask::School, "You can start school.", {"Go to school", "Work to help the family"});
    }

    void secondarySchool() {
        if (p_.edu != 1) return;
        bool can = pct(c_.school - 15 + parentIncome_ * 5);
        if (!can) {
            say("Secondary school is too far or too expensive. You leave school.", Tone::Bad);
            return;
        }
        ask(Ask::Secondary, "Continue to secondary school?", {"Yes, keep studying", "No, start working sooner"});
    }

    void afterSecondary() {
        if (p_.edu != 2 || p_.workStart != 18) return;
        bool can = pct(p_.smarts - 15 + parentIncome_ * 8 + c_.school / 5);
        if (!can) {
            say("University is out of reach for you. You head into the workforce.", Tone::Bad);
            return;
        }
        ask(Ask::University, "You could attend university (4 years, costs money).",
            {"Go to university", "Start working now"});
    }

    void pickJob() {
        int tier = p_.edu;
        if (p_.smarts > 80 && tier < 3 && pct(30)) tier++;
        if (p_.smarts < 35 && tier > 0 && pct(30)) tier--;
        p_.jobTier = tier;
        p_.job = kJobs[tier][roll(0, 3)];
        say("You become " + withArticle(p_.job) + ".", Tone::Good);
    }

    void love() {
        if (p_.married || p_.age < 22 || p_.age > 38) return;
        if (p_.age != 24 && p_.age != 28 && p_.age != 32 && p_.age != 36) return;
        if (!pct(70)) return;
        ask(Ask::Love, "You meet someone special.", {"Propose marriage", "Stay single for now"});
    }

    void family() {
        if (p_.married && p_.age >= 24 && p_.age <= 42 && pct(15)) {
            p_.kids++;
            p_.happy = clampi(p_.happy + 6);
            say("A child is born. You now have " + std::to_string(p_.kids) + ".", Tone::Good);
        }
    }

    void workYear() {
        if (p_.age < p_.workStart) return;
        if (p_.retired) {
            p_.money += (c_.wealth >= 3 ? c_.wealth : 0) - c_.wealth * 2 / 2;
            return;
        }
        int income = (p_.jobTier + 1) * c_.wealth * 2;
        int expenses = c_.wealth * 2 + p_.kids * c_.wealth + (p_.married ? c_.wealth : 0);
        p_.money += income - expenses;
    }

    void randomEvents() {
        if (p_.age < 7) return;

        if (pct(8)) {
            int dmg = roll(3, 15) * (100 - c_.health / 2) / 100;
            p_.health = clampi(p_.health - dmg);
            say("You fall seriously ill. Health -" + std::to_string(dmg) + ".", Tone::Bad);
        }
        if (pct(2)) {
            p_.health = clampi(p_.health - roll(10, 30));
            say("You are in an accident.", Tone::Bad);
        }
        if (pct(3)) {
            int gain = roll(3, 12) * c_.wealth;
            p_.money += gain;
            say("Unexpected windfall: +" + std::to_string(gain) + " savings.", Tone::Good);
        }
        if (pct(3)) {
            int loss = roll(3, 10) * c_.wealth;
            p_.money -= loss;
            p_.happy = clampi(p_.happy - 5);
            say("A crisis drains your savings: -" + std::to_string(loss) + ".", Tone::Bad);
        }
        if (p_.age >= 25 && p_.age <= 55 && p_.age >= p_.workStart && !p_.retired && pct(5)) {
            ask(Ask::Business, "A risky business opportunity appears.", {"Take the risk", "Play it safe"});
        }
    }

    void aging() {
        // The body heals, better with good healthcare, and less so with age.
        if (p_.age <= 50) p_.health = clampi(p_.health + roll(1, 3) + c_.health / 40);
        else if (p_.age <= 65) p_.health = clampi(p_.health + roll(0, 1) + c_.health / 80);

        if (p_.age > 60) p_.health = clampi(p_.health - roll(1, 3));
        else if (p_.age > 40) p_.health = clampi(p_.health - roll(0, 2));

        if (p_.money < 0) p_.happy = clampi(p_.happy - 2);
        else if (p_.money > 30) p_.happy = clampi(p_.happy + 1);
        p_.happy = clampi(p_.happy + roll(-2, 2));

        if (p_.age == 65 && !p_.retired) {
            p_.retired = true;
            say("You retire.");
        }
    }

    bool dies() {
        int pm;
        if (p_.age <= 5) {
            pm = (100 - c_.health) / 3;
            cause_ = "a childhood illness";
        } else {
            pm = 1 + (100 - p_.health) / 10;
            int over = p_.age - (c_.lifeExp - 12);
            if (over > 0) pm += over * over / 2 + over * 3;
            static const char* const causes[] = {"old age", "heart failure", "pneumonia", "a long illness", "a stroke"};
            cause_ = p_.age < 40 ? "illness or an accident" : causes[roll(0, 4)];
        }
        if (p_.health <= 0) {
            cause_ = "failing health";
            return true;
        }
        return p_.age >= 110 || permille(pm);
    }

    // ---------------------------------------------------------------- state ---
    unsigned seed_;
    std::mt19937 rng_;
    Country c_;
    Person p_;
    int parentIncome_ = 3;
    string mother_, father_, cause_;
    std::vector<Entry> story_;

    int step_ = kYearOver;     // where we are inside the current year
    Ask asking_ = Ask::None;   // the question waiting for an answer, if any
    Choice choice_;
};

}  // namespace life
