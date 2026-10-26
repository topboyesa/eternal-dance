// lifegame.cpp - a tiny text-based "real life" game.
//
// You are born in a random country to random parents, go to school,
// work, maybe marry, and eventually die. Every life is different.
//
// Build:  g++ -std=c++17 -O2 -Wall -Wextra -o lifegame lifegame.cpp
// Play:   ./lifegame            (random life)
//         ./lifegame 12345      (replay a life using a seed)
//
// Country numbers are rough, illustrative approximations, not statistics.

#include <algorithm>
#include <iostream>
#include <random>
#include <string>
#include <vector>

using std::string;

// ---------------------------------------------------------------- random ---
static std::mt19937 rng;
static int roll(int lo, int hi) { return std::uniform_int_distribution<int>(lo, hi)(rng); }
static bool pct(int p) { return roll(1, 100) <= p; }
static bool permille(int p) { return roll(1, 1000) <= p; }
static int clampi(int v, int lo = 0, int hi = 100) { return std::max(lo, std::min(hi, v)); }

// ------------------------------------------------------------------ data ---
struct Country {
    string name;
    int wealth;   // 1 (poor) .. 5 (rich)
    int lifeExp;  // typical life expectancy
    int school;   // school access, 0..100
    int health;   // healthcare quality, 0..100
};

static const std::vector<Country> kCountries = {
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

static const char* kJobs[4][4] = {
    {"subsistence farmer", "street vendor", "day laborer", "domestic worker"},
    {"shop assistant", "driver", "factory worker", "tailor"},
    {"teacher", "nurse", "technician", "office clerk"},
    {"engineer", "doctor", "lawyer", "scientist"},
};
static const char* kEduNames[4] = {"no schooling", "primary school", "secondary school", "university"};

// ---------------------------------------------------------------- person ---
struct Person {
    int age = 0;
    int health = 70, smarts = 50, happy = 60;
    int money = 0;
    int edu = 0;
    int workStart = 99;
    int kids = 0;
    bool married = false, retired = false, alive = true;
    string job = "none";
    int jobTier = 0;
};

static Country gC;
static Person p;
static int gParentIncome = 3;
static string gCause;

static string withArticle(const string& noun) {
    return (string("aeiou").find(noun[0]) != string::npos ? "an " : "a ") + noun;
}

static void say(const string& text) { std::cout << "Age " << p.age << ": " << text << "\n"; }

// Ask a multiple-choice question. If stdin closes, pick randomly so the game still finishes.
static int ask(const string& q, const std::vector<string>& opts) {
    std::cout << "\n" << q << "\n";
    for (size_t i = 0; i < opts.size(); ++i) std::cout << "  [" << i + 1 << "] " << opts[i] << "\n";
    while (true) {
        std::cout << "> " << std::flush;
        string line;
        if (!std::getline(std::cin, line)) {
            int c = roll(1, (int)opts.size());
            std::cout << c << " (auto)\n";
            return c - 1;
        }
        try {
            int n = std::stoi(line);
            if (n >= 1 && n <= (int)opts.size()) return n - 1;
        } catch (...) {}
        std::cout << "Please enter a number from 1 to " << opts.size() << ".\n";
    }
}

// ----------------------------------------------------------------- stages ---
static void birth() {
    gC = kCountries[roll(0, (int)kCountries.size() - 1)];
    gParentIncome = clampi(gC.wealth + roll(-1, 1), 1, 5);
    int parentEdu = clampi(roll(0, 3) + (gC.wealth >= 4 ? 1 : 0) - (gC.wealth == 1 ? 1 : 0), 0, 3);
    string mother = kJobs[parentEdu][roll(0, 3)];
    string father = kJobs[clampi(parentEdu + roll(-1, 1), 0, 3)][roll(0, 3)];

    p.health = clampi(45 + gC.health / 4 + roll(-10, 10));
    p.smarts = roll(30, 90);
    p.happy = clampi(50 + roll(-10, 20) + gParentIncome * 2);
    p.money = 0;

    std::cout << "=== YOU ARE BORN ===\n";
    std::cout << "Country: " << gC.name << "\n";
    std::cout << "Your mother is " << withArticle(mother) << ". Your father is " << withArticle(father) << ".\n";
    std::cout << "Family income level: " << gParentIncome << "/5\n";
}

static void startSchool() {
    bool canGo = pct(gC.school + (gParentIncome - 3) * 5);
    if (!canGo) {
        say("There is no school you can reach or afford. You work to help your family.");
        p.workStart = 12;
        return;
    }
    int c = ask("Age 6: You can start school.", {"Go to school", "Work to help the family"});
    if (c == 0) {
        p.edu = 1;
        p.smarts = clampi(p.smarts + 5);
        say("You start primary school.");
        p.workStart = 15;
    } else {
        say("You start working early. Money is tight.");
        p.money += gC.wealth;
        p.workStart = 12;
    }
}

static void secondarySchool() {
    if (p.edu != 1) return;
    bool can = pct(gC.school - 15 + gParentIncome * 5);
    if (!can) {
        say("Secondary school is too far or too expensive. You leave school.");
        return;
    }
    int c = ask("Age 13: Continue to secondary school?", {"Yes, keep studying", "No, start working sooner"});
    if (c == 0) {
        p.edu = 2;
        p.smarts = clampi(p.smarts + 5);
        say("You enroll in secondary school.");
        p.workStart = 18;
    } else {
        say("You decide school is not for you.");
    }
}

static void afterSecondary() {
    if (p.edu != 2 || p.workStart != 18) return;
    bool can = pct(p.smarts - 15 + gParentIncome * 8 + gC.school / 5);
    if (!can) {
        say("University is out of reach for you. You head into the workforce.");
        return;
    }
    int c = ask("Age 18: You could attend university (4 years, costs money).",
                {"Go to university", "Start working now"});
    if (c == 0) {
        p.edu = 3;
        p.workStart = 22;
        p.money -= gC.wealth * 4;
        p.smarts = clampi(p.smarts + 8);
        say("You begin university.");
    } else {
        say("You choose to start earning right away.");
    }
}

static void pickJob() {
    int tier = p.edu;
    if (p.smarts > 80 && tier < 3 && pct(30)) tier++;
    if (p.smarts < 35 && tier > 0 && pct(30)) tier--;
    p.jobTier = tier;
    p.job = kJobs[tier][roll(0, 3)];
    say("You become " + withArticle(p.job) + ".");
}

static void love() {
    if (p.married || p.age < 22 || p.age > 38) return;
    if (p.age != 24 && p.age != 28 && p.age != 32 && p.age != 36) return;
    if (!pct(70)) return;
    int c = ask("Age " + std::to_string(p.age) + ": You meet someone special.",
                {"Propose marriage", "Stay single for now"});
    if (c == 0) {
        if (pct(75)) {
            p.married = true;
            p.happy = clampi(p.happy + 12);
            say("They say yes! You get married.");
        } else {
            p.happy = clampi(p.happy - 8);
            say("They say no. It hurts.");
        }
    }
}

static void family() {
    if (p.married && p.age >= 24 && p.age <= 42 && pct(15)) {
        p.kids++;
        p.happy = clampi(p.happy + 6);
        say("A child is born. You now have " + std::to_string(p.kids) + ".");
    }
}

static void workYear() {
    if (p.age < p.workStart) return;
    if (p.retired) {
        p.money += (gC.wealth >= 3 ? gC.wealth : 0) - gC.wealth * 2 / 2;
        return;
    }
    int income = (p.jobTier + 1) * gC.wealth * 2;
    int expenses = gC.wealth * 2 + p.kids * gC.wealth + (p.married ? gC.wealth : 0);
    p.money += income - expenses;
}

static void randomEvents() {
    if (p.age < 7) return;

    if (pct(8)) {
        int dmg = roll(3, 15) * (100 - gC.health / 2) / 100;
        p.health = clampi(p.health - dmg);
        say("You fall seriously ill. Health -" + std::to_string(dmg) + ".");
    }
    if (pct(2)) {
        p.health = clampi(p.health - roll(10, 30));
        say("You are in an accident.");
    }
    if (pct(3)) {
        int gain = roll(3, 12) * gC.wealth;
        p.money += gain;
        say("Unexpected windfall: +" + std::to_string(gain) + " savings.");
    }
    if (pct(3)) {
        int loss = roll(3, 10) * gC.wealth;
        p.money -= loss;
        p.happy = clampi(p.happy - 5);
        say("A crisis drains your savings: -" + std::to_string(loss) + ".");
    }
    if (p.age >= 25 && p.age <= 55 && p.age >= p.workStart && !p.retired && pct(5)) {
        int c = ask("Age " + std::to_string(p.age) + ": A risky business opportunity appears.",
                    {"Take the risk", "Play it safe"});
        if (c == 0) {
            if (pct(45)) {
                int gain = roll(10, 30) * gC.wealth;
                p.money += gain;
                p.happy = clampi(p.happy + 8);
                say("It pays off! +" + std::to_string(gain) + " savings.");
            } else {
                int loss = roll(8, 20) * gC.wealth;
                p.money -= loss;
                p.happy = clampi(p.happy - 8);
                say("It fails. -" + std::to_string(loss) + " savings.");
            }
        }
    }
}

static void aging() {
    // The body heals, better with good healthcare, and less so with age.
    if (p.age <= 50) p.health = clampi(p.health + roll(1, 3) + gC.health / 40);
    else if (p.age <= 65) p.health = clampi(p.health + roll(0, 1) + gC.health / 80);

    if (p.age > 60) p.health = clampi(p.health - roll(1, 3));
    else if (p.age > 40) p.health = clampi(p.health - roll(0, 2));

    if (p.money < 0) p.happy = clampi(p.happy - 2);
    else if (p.money > 30) p.happy = clampi(p.happy + 1);
    p.happy = clampi(p.happy + roll(-2, 2));

    if (p.age == 65 && !p.retired) {
        p.retired = true;
        say("You retire.");
    }
}

static bool dies() {
    int pm;
    if (p.age <= 5) {
        pm = (100 - gC.health) / 3;
        gCause = "a childhood illness";
    } else {
        pm = 1 + (100 - p.health) / 10;
        int over = p.age - (gC.lifeExp - 12);
        if (over > 0) pm += over * over / 2 + over * 3;
        static const char* causes[] = {"old age", "heart failure", "pneumonia", "a long illness", "a stroke"};
        gCause = p.age < 40 ? "illness or an accident" : causes[roll(0, 4)];
    }
    if (p.health <= 0) { gCause = "failing health"; return true; }
    return p.age >= 110 || permille(pm);
}

// ---------------------------------------------------------------- epilogue ---
static void epilogue() {
    int score = p.happy / 2 + std::min(30, std::max(-10, p.money / 4)) + p.edu * 4 +
                (p.married ? 8 : 0) + p.kids * 3 + std::min(p.age, 90) / 3;
    std::cout << "\n=== YOU DIED ===\n";
    std::cout << "You died of " << gCause << " at age " << p.age << ".\n\n";
    std::cout << "Born in:     " << gC.name << " (family income " << gParentIncome << "/5)\n";
    std::cout << "Education:   " << kEduNames[p.edu] << "\n";
    std::cout << "Career:      " << p.job << "\n";
    std::cout << "Family:      " << (p.married ? "married" : "never married") << ", " << p.kids
              << (p.kids == 1 ? " child" : " children") << "\n";
    std::cout << "Savings:     " << p.money << "\n";
    std::cout << "Happiness:   " << p.happy << "/100\n";
    std::cout << "Life score:  " << score << "\n";
    std::cout << "\nLife expectancy where you were born: about " << gC.lifeExp << ". You lived "
              << p.age << ".\n";
}

int main(int argc, char** argv) {
    unsigned seed = argc > 1 ? (unsigned)std::stoul(argv[1]) : std::random_device{}();
    rng.seed(seed);
    std::cout << "REAL LIFE: the game  (seed " << seed << ")\n\n";

    birth();
    while (p.alive) {
        p.age++;
        if (p.age == 6) startSchool();
        if (p.age == 13) secondarySchool();
        if (p.age == 18) afterSecondary();
        if (p.age == p.workStart) pickJob();
        love();
        family();
        workYear();
        randomEvents();
        aging();
        if (dies()) p.alive = false;
    }
    epilogue();
    return 0;
}
