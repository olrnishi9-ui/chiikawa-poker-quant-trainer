#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
using namespace std;

using Cards = vector<int>;
using Four = array<int,4>;
mt19937 rng(random_device{}()), analysisRng(random_device{}());
const string ranks="23456789TJQKA", suits="cdhs";
const string streets[]={"Preflop","Flop","Turn","River"};
const string names[]={"You","Usagi","Hachiware","Chiikawa"};
const int BB=10, BUY=1000, N=3000;

double unit(mt19937& g) {
    return generate_canonical<double,32>(g);
}

int roll(int n) {
    return uniform_int_distribution<int>(1,n)(rng);
}

string line(string prompt) {
    cout << prompt << flush;
    string s;
    if (!getline(cin,s) || s=="q") throw 0;
    return s;
}

template<class T> bool parse(string s,T& x) {
    istringstream in(s);
    char junk;
    return (in>>x) && !(in>>junk);
}

string cards(const Cards& a) {
    string s;
    for (int c:a)
        s+=string(1,ranks[c%13])+suits[c/13]+" ";
    return s;
}

// Score the best five directly.
// Category followed by five base-15 digits.
int score(int kind, Cards digits) {
    digits.resize(5);
    for (int d:digits) kind=15*kind+d;
    return kind;
}

int straight(int mask) {
    if (mask & (1<<14)) mask|=2; // Ace also plays low

    for (int h=14;h>=5;--h)
        if (((mask>>(h-4))&31)==31) return h;

    return 0;
}

int evaluate(const Cards& hole,const Cards& board) {
    int n[15]={}, suit[4]={}, mask=0;

    for (auto a:{&hole,&board})
        for (int c:*a) {
            int r=c%13+2;
            ++n[r];
            mask|=1<<r;
            suit[c/13]|=1<<r;
        }

    Cards high,pairs,flush;
    int trips=0,quad=0;

    for (int r=14;r>=2;--r) {
        if (n[r]) high.push_back(r);
        if (n[r]>=2) pairs.push_back(r);
        if (n[r]>=3 && !trips) trips=r;
        if (n[r]==4) quad=r;
    }

    for (int m:suit) {
        if (int h=straight(m))
            return score(8,{h});

        Cards v;

        for (int r:high)
            if (m&(1<<r)) v.push_back(r);

        if (v.size()>=5) flush=v;
    }

    auto kick=[&](int k,Cards v) {
        for (int r:high)
            if (find(v.begin(),v.end(),r)==v.end())
                v.push_back(r);

        // Only ranks that fit in five cards can break ties.
        v.resize(k==7?2:k==1?4:3);
        return score(k,v);
    };

    if (quad)
        return kick(7,{quad});

    if (trips)
        for (int p:pairs)
            if (p!=trips)
                return score(6,{trips,p});

    if (!flush.empty())
        return score(5,flush);

    if (int h=straight(mask))
        return score(4,{h});

    if (trips)
        return kick(3,{trips});

    if (pairs.size()>1)
        return kick(2,{pairs[0],pairs[1]});

    if (!pairs.empty())
        return kick(1,pairs);

    return score(0,high);
}

int category(int v) {
    return v/759375; // 15^5
}

string hand(int v) {
    static const string label[]={
        "High card","Pair","Two pair","Trips","Straight",
        "Flush","Full house","Quads","Straight flush"
    };

    int k=category(v), r=v/50625%15;

    if (k==8 && r==14)
        return "Royal flush";

    string detail(1,ranks[r-2]);

    if (k==2 || k==6)
        detail+=string("/")+ranks[v/3375%15-2];

    return label[k]+" ("+detail+")";
}

// ------------------------------------------------------------
// Player and session state
// ------------------------------------------------------------

struct Player {
    int stack=BUY, bet=0, paid=0, last=-1;
    Cards hole;
};

array<Player,4> p;

Cards board,runout;

int dealer,street,price,increment,active;

int hands=0,good=0,graded=0,buys=1;
int peak=0,drawdown=0,bonus=0;

bool quiz=false;

struct Decision {
    int risk,round;
    string action,alternative;
    double equity,odds,edge;
};

vector<Decision> review;

struct Forecast {
    int field=0;
    double eq=0;
};

Forecast model,personal;

struct Calibration {
    int n=0;
    double forecasts=0,results=0;

    void print(string title) const {
        if (n)
            cout << title << " (" << n << ") "
                 << 100*forecasts/n
                 << "% predicted / "
                 << 100*results/n
                 << "% realized\n";
    }
};

Calibration autoCal,myCal;

// ------------------------------------------------------------
// Table utilities and pot calculations
// ------------------------------------------------------------

bool has(int mask,int i) {
    return mask&(1<<i);
}

int countSeats(int mask) {
    int n=0;

    for (;mask;mask&=mask-1)
        ++n;

    return n;
}

Four contributions() {
    Four t{};

    for (int i=0;i<4;++i)
        t[i]=p[i].paid;

    return t;
}

int pot() {
    auto t=contributions();
    return accumulate(t.begin(),t.end(),0);
}

int winners(int field,const Four& value) {
    int best=-1,w=0;

    for (int i=0;i<4;++i)
        if (has(field,i)) {
            if (value[i]>best) {
                best=value[i];
                w=0;
            }

            if (value[i]==best)
                w|=1<<i;
        }

    return w;
}

double share(int field,const Four& value) {
    int w=winners(field,value);

    return has(w,0)?1.0/countSeats(w):0;
}

// Each contribution threshold ends one pot layer.
// Folded money stays in the pot.
// Layers with identical eligible players are combined.
template<class F>
void pots(Four paid,int field,F visit) {
    Four levels=paid;
    sort(levels.begin(),levels.end());

    int prev=0,last=0,total=0;

    for (int h:levels)
        if (h>prev) {
            int seats=0;

            for (int i=0;i<4;++i)
                if (paid[i]>=h)
                    seats|=1<<i;

            if (last!=(field&seats) && total) {
                visit(total,last);
                total=0;
            }

            last=field&seats;
            total+=(h-prev)*countSeats(seats);
            prev=h;
        }

    if (total)
        visit(total,last);
}

void pay(int i,int amount) {
    p[i].stack-=amount;
    p[i].paid+=amount;
    p[i].bet+=amount;
}

// ------------------------------------------------------------
// AI hand-strength model
// ------------------------------------------------------------

// Each bot sees only its own cards and the public board.
double strength(const Cards& hole) {
    int a=hole[0]%13+2;
    int b=hole[1]%13+2;

    if (a<b) swap(a,b);

    if (board.empty()) {
        if (a==b)
            return .55+.029*a;

        return (a+b)/34.0
             + .07*(a-b<=2)
             + .07*(hole[0]/13==hole[1]/13);
    }

    int v=evaluate(hole,board);
    int k=category(v);

    static const double base[]={
        .12,.36,.65,.80,.88,.92,.96,.98,.99
    };

    double s=base[k];

    if (k<3)
        s+=(v/50625%15)/70.0;

    // Discount a pair that exists entirely on the board.
    if (k==1 && a!=v/50625%15 && b!=v/50625%15)
        s-=.23;

    int n[4]={};

    for (int c:board) ++n[c/13];
    for (int c:hole) ++n[c/13];

    // Flush draw bonus.
    if (street<3 && *max_element(n,n+4)==4)
        s+=.15;

    return min(.99,s);
}

double continueProb(int i,double s,int cost,int pool) {
    // Usagi continues widest.
    // Hachiware is balanced.
    // Chiikawa requires substantially stronger hands.
    static const double threshold[]={0,.28,.40,.54};

    return clamp(
        .5+3*(s-threshold[i]-.8*cost/(pool+cost)),
        .035,
        .995
    );
}

// ------------------------------------------------------------
// Monte Carlo equity and expected value
// ------------------------------------------------------------

// No access to the real runout or rival hole cards in these trials.
struct Trial {
    Four value{};
    array<double,4> power{};
};

struct Estimate {
    double equity=0,odds=0,ev=0;
    vector<Trial> trials;
};

double payout(const Four& t,int field,const Four& v) {
    double result=0;

    pots(t,field,[&](int chips,int seats) {
        result+=chips*share(seats,v);
    });

    return result;
}

Estimate simulate(int cost) {
    Estimate e;
    Cards unknown;

    // Remove only the information actually known to the player.
    for (int c=0;c<52;++c)
        if (find(board.begin(),board.end(),c)==board.end() &&
            find(p[0].hole.begin(),p[0].hole.end(),c)
                ==p[0].hole.end())
            unknown.push_back(c);

    Four t=contributions();
    t[0]+=cost;

    // Price the existing pot against all live hands.
    // Only all-ins are capped before they act.
    // Don't assume any future contributions.
    int eligible=0;
    vector<pair<int,int>> layers;

    pots(t,active,[&](int n,int field) {
        if (!has(field,0)) return;

        eligible+=n;

        for (int i=1;i<4;++i)
            if (has(active,i) && p[i].stack)
                field|=1<<i;

        layers.push_back({n,field});
    });

    if (eligible)
        e.odds=double(cost)/eligible;

    e.trials.resize(N);

    for (auto& z:e.trials) {
        shuffle(unknown.begin(),unknown.end(),analysisRng);

        Cards b=board;
        int j=0;

        while (b.size()<5)
            b.push_back(unknown[j++]);

        z.value[0]=evaluate(p[0].hole,b);

        for (int i=1;i<4;++i)
            if (has(active,i)) {
                Cards h={unknown[j],unknown[j+1]};
                j+=2;

                z.value[i]=evaluate(h,b);
                z.power[i]=strength(h);
            }

        e.equity+=share(active,z.value);

        for (auto [n,field]:layers)
            e.ev+=n*share(field,z.value);
    }

    e.equity/=N;
    e.ev=e.ev/N-cost;

    return e;
}

// Reuse the same scenarios for raise evaluation.
// Rivals can fold or match once, with stack caps.
double raiseEV(int target,const Estimate& e) {
    int risk=target-p[0].bet;
    double result=0;

    for (const auto& z:e.trials) {
        Four t=contributions();
        t[0]+=risk;

        int field=active;
        int pool=pot()+risk;

        for (int i=1;i<4;++i)
            if (has(active,i)) {
                int c=min(p[i].stack,target-p[i].bet);

                if (c && unit(analysisRng)>
                    continueProb(i,z.power[i],c,pool)) {
                    field^=1<<i;
                } else {
                    t[i]+=c;
                    pool+=c;
                }
            }

        result+=payout(t,field,z.value);
    }

    return result/N-risk;
}

// ------------------------------------------------------------
// Human decisions and decision-quality recording
// ------------------------------------------------------------

// Actions are street totals. -1 means fold.
int human(int cost,int low,int high,bool canRaise) {
    cout << "\nYou: " << cards(p[0].hole)
         << " Board: " << cards(board)
         << " Pot " << pot()
         << " | In this street " << p[0].bet << "\n";

    for (int i=0;i<4;++i)
        if (has(active,i))
            cout << names[i]
                 << " [" << p[i].stack << "] ";

    cout << "\n";

    // Optional prediction before revealing the model estimate.
    if (quiz)
        for (;;) {
            string s=line("Predict equity % first (Enter skips): ");

            if (s.empty()) break;

            double g;

            if (parse(s,g) && g>=0 && g<=100) {
                personal={active,g/100};
                break;
            }
        }

    Estimate e=simulate(cost);
    model={active,e.equity};

    cout << "Equity " << e.equity*100
         << "% | Pot odds " << e.odds*100
         << "% | ";

    if (cost)
        cout << "Call " << cost
             << " | Call EV "
             << showpos << e.ev << noshowpos;
    else
        cout << "Free check | Call EV n/a | Check-down EV "
             << e.ev;

    cout << "\n";

    for (;;) {
        cout << (cost?"f fold / c call":"c check");

        if (canRaise)
            cout << " / r TOTAL ["
                 << min(low,high) << ".." << high
                 << "] / a all-in";

        string s=line(" / q quit > ");

        int target=p[0].bet+cost;
        int risk=cost;

        double edge=e.ev;

        string action="Call "+to_string(cost);
        string alternative="fold";

        if (s=="f" && cost) {
            target=-1;
            edge=-e.ev;
            action="Fold";
            alternative="call";
        }
        else if (s=="c") {
            // Free checks are not scored.
            if (!cost) return target;
        }
        else if (canRaise &&
                 (s=="a" || s.substr(0,2)=="r ")) {
            if (s=="a") {
                target=high;
            }
            else if (!parse(s.substr(2),target)) {
                continue;
            }

            if (target<min(low,high) || target>high)
                continue;

            risk=target-p[0].bet;

            // Compare the raise with the best passive alternative.
            edge=raiseEV(target,e)-max(0.0,e.ev);

            action=(price?"Raise to ":"Bet ")
                  +to_string(target);

            alternative=!cost?"check":
                        e.ev>0?"call":"fold";
        }
        else {
            continue;
        }

        // Freeze the evaluation immediately, before future cards.
        review.push_back({
            risk,
            street,
            action,
            alternative,
            e.equity,
            e.odds,
            edge
        });

        return target;
    }
}

// ------------------------------------------------------------
// AI decisions
// ------------------------------------------------------------

int bot(int i,int cost,int low,int high,bool canRaise) {
    static const double bluff[]={0,.24,.055,.012};
    static const double value[]={0,.63,.72,.84};

    double s=strength(p[i].hole);

    double aggression=
        s>value[i]?(i==3?.32:.72):bluff[i];

    // Re-raising is less common than opening the betting.
    if (p[i].last!=-1)
        aggression*=.23;

    // Be more cautious against large bets.
    if (cost>pot()*.3 && s<.75)
        aggression*=.2;

    if (canRaise && unit(rng)<aggression) {
        int size=int((pot()+cost)*(.38+.5*unit(rng)));

        return min(high,max(low,price+size));
    }

    if (cost &&
        unit(rng)>continueProb(i,s,cost,pot()))
        return -1;

    return p[i].bet+cost;
}

// ------------------------------------------------------------
// No-limit betting engine
// ------------------------------------------------------------

void betting() {
    price=street?0:BB;
    increment=BB;

    for (auto& x:p) {
        x.last=-1;

        if (street)
            x.bet=0;
    }

    // Preflop starts left of BB.
    // Other streets start left of the dealer.
    int cursor=street?dealer:(dealer+2)%4;

    while (countSeats(active)>1) {
        int able=0,largest=0;

        for (int i=0;i<4;++i)
            if (has(active,i)) {
                if (p[i].stack)
                    ++able;
                else
                    largest=max(largest,p[i].bet);
            }

        if (!able) return;

        if (able==1)
            price=largest;

        int i=-1;

        // Find the next player who still owes an action.
        for (int j=1;j<=4;++j) {
            int k=(cursor+j)%4;

            if (has(active,k) && p[k].stack &&
                (p[k].bet<price ||
                 (able>1 && p[k].last<0))) {
                i=k;
                break;
            }
        }

        if (i<0) return;

        cursor=i;
        Player& x=p[i];

        int cost=min(x.stack,price-x.bet);
        int high=x.bet+x.stack;
        int low=price+increment;

        // Cumulative short all-ins may reopen a closed raise.
        bool rival=false;

        for (int j=0;j<4;++j)
            if (i!=j && has(active,j) &&
                p[j].stack+p[j].bet>price)
                rival=true;

        bool canRaise=
            rival && high>price &&
            (x.last<0 || price-x.last>=increment);

        int t=i?bot(i,cost,low,high,canRaise):
                human(cost,low,high,canRaise);

        cout << names[i];

        if (t<0) {
            active^=1<<i;
            cout << " folded\n";
            continue;
        }

        if (t>price) {
            cout << (price?" raised to ":" bet ") << t;

            increment=max(increment,t-price);
            price=t;
        }
        else if (cost) {
            cout << " called " << cost;
        }
        else {
            cout << " checked";
        }

        pay(i,t-x.bet);
        x.last=price;

        cout << (x.stack?"":" (all-in)") << "\n";
    }
}

// ------------------------------------------------------------
// Settlement and calibration
// ------------------------------------------------------------

void calibrate(Calibration& c,Forecast f,const Four& v) {
    if (!f.field) return;

    ++c.n;
    c.forecasts+=f.eq;
    c.results+=share(f.field,v);
}

void settle() {
    Four value{};

    for (int i=0;i<4;++i) {
        value[i]=evaluate(p[i].hole,runout);

        if (countSeats(active)>1 && has(active,i))
            cout << names[i] << ": "
                 << cards(p[i].hole)
                 << hand(value[i]) << "\n";
    }

    // Calibration uses the field at prediction time.
    // Even folded hands have a pre-dealt, hidden runout.
    calibrate(autoCal,model,value);
    calibrate(myCal,personal,value);

    Four t=contributions();
    Four sorted=t;

    sort(sorted.begin(),sorted.end());

    // Return uncalled bets before distributing the pots.
    for (int i=0;i<4;++i)
        if (t[i]>sorted[2]) {
            p[i].stack+=t[i]-sorted[2];

            cout << names[i]
                 << (i?" gets ":" get ")
                 << t[i]-sorted[2]
                 << " back uncalled.\n";

            t[i]=sorted[2];
        }

    pots(t,active,[&](int chips,int seats) {
        int w=winners(seats,value);
        int n=countSeats(w);
        int extra=chips%n;

        // Odd chips go left of the dealer first.
        for (int j=1;j<=4;++j) {
            int i=(dealer+j)%4;

            if (!has(w,i)) continue;

            int award=chips/n+(extra>0);

            if (extra) --extra;

            p[i].stack+=award;

            cout << names[i]
                 << (i?" wins ":" win ")
                 << award << " with "
                 << (countSeats(seats)>1?
                     hand(value[i]):"no contest")
                 << "\n";
        }
    });
}

void track() {
    int profit=p[0].stack-buys*BUY;

    peak=max(peak,profit);
    drawdown=max(drawdown,peak-profit);
}

// ------------------------------------------------------------
// Main hand lifecycle
// ------------------------------------------------------------

void play() {
    dealer=++hands%4;
    active=15;

    board.clear();
    review.clear();

    model={};
    personal={};

    Cards deck(52);

    iota(deck.begin(),deck.end(),0);
    shuffle(deck.begin(),deck.end(),rng);

    for (int i=0;i<4;++i) {
        // Busted opponents automatically reload.
        if (i && !p[i].stack)
            p[i].stack=BUY;

        p[i].paid=p[i].bet=0;

        p[i].hole={
            deck[2*i],
            deck[2*i+1]
        };
    }

    runout.assign(deck.begin()+8,deck.begin()+13);

    int opening=p[0].stack;

    cout << "\nHand " << hands
         << " | Dealer " << names[dealer] << "\n";

    // Small blind and big blind.
    for (int j=1;j<=2;++j) {
        int i=(dealer+j)%4;
        int blind=min(p[i].stack,BB*j/2);

        pay(i,blind);

        cout << names[i]
             << " posts " << blind << "\n";
    }

    for (street=0;
         street<4 && countSeats(active)>1;
         ++street) {

        if (street)
            board.assign(
                runout.begin(),
                runout.begin()+street+2
            );

        cout << "\n" << streets[street]
             << "  " << cards(board) << "\n";

        betting();
    }

    settle();
    track();

    cout << "\nOutcome: "
         << showpos << p[0].stack-opening << noshowpos
         << " chips\n"
         << "Decision review (largest amounts first)\n";

    stable_sort(
        review.begin(),
        review.end(),
        [](const Decision& a,const Decision& b) {
            return a.risk>b.risk;
        }
    );

    if (review.empty())
        cout << "No priced decisions.\n";

    for (const auto& d:review) {
        bool flat=abs(d.edge)<1e-7;

        if (!flat) {
            ++graded;
            good+=d.edge>0;
        }

        cout << streets[d.round]
             << " | " << d.action
             << " | "
             << (flat?"Even":d.edge>0?"+EV":"-EV")
             << " "
             << showpos << d.edge << noshowpos
             << " vs " << d.alternative
             << " | equity " << d.equity*100
             << "% | odds " << d.odds*100
             << "%\n";
    }
}

// ------------------------------------------------------------
// Session scoreboard
// ------------------------------------------------------------

void stats() {
    cout << "\nStack " << p[0].stack
         << " | Net " << p[0].stack-buys*BUY
         << " | Rebuys " << buys-1
         << " | Max drawdown " << drawdown
         << " | Bonuses " << bonus
         << "\nDecision Score ";

    if (graded)
        cout << 100.0*good/graded
             << "% (" << good << "/" << graded << ")";
    else
        cout << "pending";

    cout << "\n";

    autoCal.print("Model");
    myCal.print("Your estimates");
}

// ------------------------------------------------------------
// Timed quantitative drills
// ------------------------------------------------------------

void drill() {
    int a=roll(9),b=roll(9);
    double answer;

    cout << "\n20 seconds for 10 chips. Enter skips.\n";

    switch (roll(4)) {
    case 1:
        cout << "40% to gain " << 10*a
             << ", else lose " << 10*b
             << ". EV?";

        answer=4*a-6*b;
        break;

    case 2:
        cout << "Pot " << a*10
             << " including bet. Call " << b*5
             << ". Break-even %?";

        answer=100.0*b/(2*a+b);
        break;

    case 3:
        cout << "Long " << a
             << " contracts bought at " << b
             << ". New fair price 7. Expected profit?";

        answer=a*(7-b);
        break;

    default:
        cout << "Two fair dice. Probability (%) of sum "
             << a+2 << "?";

        answer=100.0*(6-abs(7-a-2))/36;
    }

    using Clock=chrono::steady_clock;

    auto start=Clock::now();

    string s=line(" > ");

    double elapsed=
        chrono::duration<double>(Clock::now()-start).count();

    double guess;

    if (elapsed<=20 &&
        parse(s,guess) &&
        abs(guess-answer)<=.051) {

        p[0].stack+=10;
        bonus+=10;

        track();

        cout << "+10 chips! ";
    }
    else {
        cout << (elapsed>20?"Too late. ":"No bonus. ");
    }

    cout << "Answer " << answer
         << " | " << elapsed << "s\n";
}

// ------------------------------------------------------------
// Optional market-making exercise
// ------------------------------------------------------------

// Two quotes and one public update.
// Paper positions never touch poker chips.
void market() {
    int first=roll(6);
    int position=0;

    double cash=0;

    cout << "Contract pays 10 x sum of two fair dice. "
         << "Customer value = fair + random integer [-12,12].\n";

    for (int round=0;round<2;++round) {
        if (round)
            cout << "First die: " << first
                 << ". Update your quote.\n";

        int mid,width,size;

        for (;;) {
            istringstream in(line(
                "Fair price (10-120), spread (1-20), "
                "size (1-10), space separated: "
            ));

            if (in>>mid>>width>>size &&
                mid>=10 && mid<=120 &&
                width>=1 && width<=20 &&
                size>=1 && size<=10)
                break;
        }

        double bid=mid-width*.5;
        double ask=mid+width*.5;

        int fair=round?10*first+35:70;
        int client=fair+roll(25)-13;

        // A positive fill means the player buys contracts.
        // A negative fill means the player sells contracts.
        int fill=client<=bid?size:
                 client>=ask?-size:0;

        cash-=fill*(fill>0?bid:ask);
        position+=fill;

        cout << "Bid " << bid
             << " / ask " << ask
             << " | Fair " << fair
             << " | Fill " << fill
             << " | Position " << position
             << " | Cash " << cash << "\n";
    }

    int end=10*(first+roll(6));

    cout << "Settlement " << end
         << " | Paper P&L "
         << cash+position*end << "\n";
}

// ------------------------------------------------------------
// Entry point
// ------------------------------------------------------------

int main() {
    cout << fixed << setprecision(2)
         << "Chiikawa Poker - Quant Trainer | 5/10 | Play chips only\n"
         << "Usagi: loose-aggressive | Hachiware: balanced value"
         << " | Chiikawa: tight-passive\n"
         << "Model EV assumes uniform hands and no later bets."
         << " Free checks ungraded.\n";

    try {
        for (;;) {
            stats();

            if (!p[0].stack) {
                if (line("Busted. Rebuy 1000? [y/N] ")!="y")
                    break;

                ++buys;
                p[0].stack=BUY;
            }

            for (;;) {
                cout << "Quiz "
                     << (quiz?"on":"off") << ". ";

                string s=line(
                    "Enter deal / t toggle quiz"
                    " / m market / q quit > "
                );

                if (s.empty()) break;

                if (s=="t") quiz=!quiz;

                if (s=="m") market();
            }

            play();

            if (hands%3==0 && p[0].stack)
                drill();
        }
    }
    catch (int) {
        cout << "\nSession closed.\n";
    }

    return 0;
}

// END OF FILE
