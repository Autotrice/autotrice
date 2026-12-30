/**
 * @file zero_amount_guard_test.cpp
 * @brief #4493: one rule for an amount of zero. An effect whose amount works out to 0 resolves and does nothing; one
 *        whose amount can't be worked out is refused with a reason. The table goes through every effect API the server
 *        knows: each has a zero-amount script here or a reason why it has no such amount, so a new API can't be added
 *        without saying which. A source scan keeps `!amountOf(...) || n <= 0` (which mixes the two up) out.
 * @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QMap>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QString>
#include <functional>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Zero: nothing may happen. Acts: the effect still does something with an amount of 0 (the reason is in the row).
enum class Does
{
    Nothing,
    Acts,
};

/// One zero-amount link. X is a count of attacking creatures, so it is worked out and comes to 0.
struct ZeroRow
{
    const char *link;    ///< without its `A:SP$ `
    const char *targets; ///< one letter per arrow: b and m the bears of player 0, o the opponent
    Does does = Does::Nothing;
    const char *svars = ""; ///< further SVar lines
    const char *api = "";   ///< the effect the row is about, when it is not the first word
};

const ZeroRow kRows[] = {
    // Built-in arms.
    {"GainLife | LifeAmount$ X", ""},
    {"LoseLife | Defined$ You | LifeAmount$ X", ""},
    {"DealDamage | ValidTgts$ Creature | NumDmg$ X", "b"},
    {"DealDamage | ValidTgts$ Player | NumDmg$ X", "o"},
    {"DealDamage | ValidTgts$ Any | TargetMin$ 0 | TargetMax$ 2 | NumDmg$ X | DividedAsYouChoose$ X", "bm"},
    {"DamageAll | ValidCards$ Creature | ValidPlayers$ Player | NumDmg$ X", ""},
    {"Mill | Defined$ You | NumCards$ X", ""},
    {"Discard | Defined$ You | Mode$ TgtChoose | NumCards$ X", ""},
    {"Sacrifice | Defined$ You | SacValid$ Creature | Amount$ X", ""},
    {"Token | TokenScript$ zero_bear | TokenAmount$ X", ""},
    {"Pump | ValidTgts$ Creature | NumAtt$ +X | NumDef$ +X", "b"},
    {"PumpAll | ValidCards$ Creature | NumAtt$ +X | NumDef$ +X", ""},
    {"PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ X", "b"},
    {"PutCounter | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2 | CounterType$ P1P1 | CounterNum$ X | "
     "DividedAsYouChoose$ X",
     "bm"},
    {"PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ X", ""},
    {"PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ X", ""},
    {"PutCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ X", ""},
    {"PutCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ X | CounterType2$ LOYALTY | "
     "CounterNum2$ X",
     ""},
    {"RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ X", "b"},
    {"RemoveCounter | Choices$ Creature | CounterType$ P1P1 | CounterNum$ X", ""},
    {"RemoveCounter | Choices$ Creature | CounterType$ Any | CounterNum$ X", ""},
    {"Charm | MinCharmNum$ 0 | CharmNum$ X | Choices$ DBGain,DBLose", "", Does::Nothing,
     "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1\n"},
    {"Repeat | MaxRepeat$ X | RepeatSubAbility$ DBGain", "", Does::Nothing,
     "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    // Handlers.
    {"MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | CounterType$ P1P1 | CounterNum$ X", "bm"},
    {"AddOrRemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ X", "b"},
    {"MultiplyCounter | ValidTgts$ Creature | CounterType$ P1P1", "m"}, // the other bear has none to double
    {"Draw | NumCards$ X", ""},
    {"Poison | Defined$ Opponent | Num$ X", ""},
    {"EachDamage | ValidCards$ Creature.YouCtrl | NumDmg$ X | ValidTgts$ Creature", "b"},
    {"PreventDamage | ValidTgts$ Any | Amount$ X", "b"},
    {"PreventDamage | ValidTgts$ Any | TargetMin$ 0 | TargetMax$ 2 | Amount$ X | DividedAsYouChoose$ X", "bm"},
    {"Proliferate | Amount$ X", ""},
    {"Scry | ScryNum$ X", ""},
    {"Surveil | Amount$ X", ""},
    {"Dig | DigNum$ X | RestRandomOrder$ True", ""},
    {"DigMultiple | DigNum$ X | Reveal$ True | ChangeValid$ Creature,Land | Optional$ True | "
     "DestinationZone$ Battlefield | RestRandomOrder$ True",
     ""},
    {"DigUntil | Amount$ X | Valid$ Creature | FoundDestination$ Hand | RevealedDestination$ Library | "
     "RevealedLibraryPosition$ -1",
     ""},
    {"PeekAndReveal | Defined$ You | PeekAmount$ X", ""},
    {"RearrangeTopOfLibrary | Defined$ You | NumCards$ X", ""},
    {"Reveal | ValidTgts$ Player | NumCards$ X", "o"},
    {"Seek | Num$ X | Type$ Card.Land", ""},
    {"MakeCard | Name$ Test Bear | Zone$ Hand | Conjure$ True | Amount$ X", ""},
    {"Mana | Produced$ G | Amount$ X", ""},
    {"Manifest | Amount$ X", ""},
    {"ManifestDread | Amount$ X", ""},
    {"Cloak | Amount$ X", ""},
    {"Investigate | Num$ X", ""},
    {"Play | ValidZone$ Hand | Valid$ Creature.YouOwn | WithoutManaCost$ True | Optional$ True | Amount$ X", ""},
    {"CopySpellAbility | Defined$ Parent | Amount$ X", ""},
    {"Explore | ValidTgts$ Creature | Num$ X", "b"},
    {"TargetOnly | ValidTgts$ Creature | SubAbility$ DBEndure", "b", Does::Nothing,
     "SVar:DBEndure:DB$ Endure | Defined$ Targeted | Num$ X\n", "Endure"},
    {"Blight | Defined$ You | Num$ X", ""},
    {"Untap | UntapUpTo$ True | UntapType$ Land | Amount$ X", ""},
    {"RollDice | Amount$ X | Sides$ 6 | ResultSubAbilities$ 1-6:DBGain", "", Does::Nothing,
     "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"FlipCoin | Amount$ X | WinSubAbility$ DBGain", "", Does::Nothing, "SVar:DBGain:DB$ GainLife | LifeAmount$ 1\n"},
    {"ChooseCard | Defined$ You | Choices$ Creature | Amount$ X | Mandatory$ True", ""},
    {"CopyPermanent | ValidTgts$ Creature | NumCopies$ X", "b"},
    {"AddTurn | Defined$ You | NumTurns$ X", ""},
    {"SkipTurn | Defined$ You | NumTurns$ X", ""},
    {"AddPhase | ExtraPhase$ Combat | AfterPhase$ Main2 | NumPhases$ X", ""},
    {"ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Land.Basic | ChangeNum$ X | NoShuffle$ True", ""},
    {"ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | ChangeNum$ X", ""},
    {"ExchangeLifeVariant | Defined$ You | Mode$ Toughness", ""}, // replaced by the Tree of Redemption tests below
    // A known 0 that is still something to do.
    {"Connive | ValidTgts$ Creature | ConniveNum$ X", "b", Does::Acts}, // the creature still connives (CR 701.50b)
    {"Discover | Num$ X", "", Does::Acts},                              // exiles until a mana value of 0
    {"Incubate | Amount$ X", "", Does::Acts},                           // makes the token, with no counters
    {"Amass | Type$ Zombie | Num$ X", "", Does::Acts},                  // makes the 0/0 Army when there is none
    {"ChangeZoneAll | ChangeType$ Creature.YouOwn | Origin$ Graveyard | Destination$ Battlefield | "
     "WithCountersType$ P1P1 | WithCountersAmount$ X",
     "", Does::Acts},                                           // the cards move, with no counters
    {"Empower | Type$ Jace | Num$ X", "", Does::Acts},          // makes the Jace when there is none
    {"SetLife | Defined$ You | LifeAmount$ X", "", Does::Acts}, // 0 is the new life total, not a number of times
};

/// Every other API, by why no amount of its own can come to 0.
const QMap<QString, QStringList> &withoutAmount()
{
    static const QMap<QString, QStringList> reasons = {
        {QStringLiteral("only a written number above 0 is read; anything else is refused by the support check"),
         {"RemoveCounterAll", "TimeTravel", "Ripple"}},
        {QStringLiteral("does one thing to what it names, however many that is; no number of times"),
         {"Airbend",
          "AlterAttribute",
          "Animate",
          "AnimateAll",
          "Assimilate",
          "Attach",
          "Unattach",
          "AttackEnlist",
          "AttackExert",
          "Balance",
          "BecomesBlocked",
          "Block",
          "Cascade",
          "ChangeCombatants",
          "ChangeTargets",
          "ChangeText",
          "Clone",
          "ControlPlayer",
          "ControlSpell",
          "Counter",
          "Craft",
          "Crew",
          "Debuff",
          "Destroy",
          "DestroyAll",
          "Detain",
          "Draft",
          "Effect",
          "ExchangeControl",
          "ExchangeLife",
          "ExchangePower",
          "ExchangeTextBox",
          "Fight",
          "GainControl",
          "GainControlVariant",
          "Goad",
          "Learn",
          "LookAt",
          "Meld",
          "MustBlock",
          "PermanentCreature",
          "PermanentNoncreature",
          "Phases",
          "Protection",
          "ProtectionAll",
          "PutSticker",
          "Regenerate",
          "RemoveFromCombat",
          "RevealHand",
          "Saddle",
          "SacrificeAll",
          "SetState",
          "Shuffle",
          "Soulbond",
          "SwitchBlock",
          "Tap",
          "TapAll",
          "TapOrUntap",
          "TapOrUntapAll",
          "TaporUntapAll",
          "UnlockDoor",
          "UntapAll"}},
        {QStringLiteral("a fact of the game or the turn that is or isn't so"),
         {"BecomeMonarch", "ChaosEnsues", "DayTime", "EndCombatPhase", "EndOfTurn", "EndTurn", "Fog", "GameDrawn",
          "LosesGame", "Planeswalk", "RestartGame", "ReverseTurnOrder", "RingTemptsYou", "RollPlanarDice", "SkipPhase",
          "TakeInitiative", "Venture", "WinsGame"}},
        {QStringLiteral("a choice, a branch or a note; what it leads to is a link of its own"),
         {"ActivateAbility", "AssignGroup",   "BidLife",          "BlankLine",     "Bookkeeping",  "Branch",
          "CharmMemory",     "ChooseColor",   "ChooseDirection",  "ChooseEvenOdd", "ChooseNumber", "ChoosePlayer",
          "ChooseSource",    "ChooseType",    "ChosenModeRecord", "Clash",         "Cleanup",      "DamageResolve",
          "DelayedTrigger",  "GenericChoice", "NameCard",         "Nothing",       "ReorderZone",  "RepeatEach",
          "StoreSVar",       "TargetOnly",    "TwoPiles",         "Vote",          "VoteDone"}},
        {QStringLiteral("its number is a value carried on or set, for which 0 is as good as any other"),
         {"ChangeSpeed", "ChangeX", "DrainMana", "ImmediateTrigger", "ManaReflected", "Station"}},
        {QStringLiteral("always one: a card is drawn and one is discarded"), {"Recruit"}},
    };
    return reasons;
}

/// Watches what a zero may not set off. Each trigger gains nothing the test reads; its offer is what counts.
const char *kWatcher = "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ LifeGained | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "T:Mode$ LifeLost | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "T:Mode$ CounterAdded | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "T:Mode$ Drawn | ValidPlayer$ Player | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "T:Mode$ Discarded | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "T:Mode$ Sacrificed | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "T:Mode$ Scry | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "T:Mode$ Surveil | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "T:Mode$ Connives | ValidCard$ Creature | TriggerZones$ Battlefield | Execute$ TrigMill\n"
                       "SVar:TrigMill:DB$ Mill | Defined$ You | NumCards$ 1\n";

const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";
const char *kForest = "Name:Forest\nTypes:Basic Land Forest\n";
const char *kZeroX = "SVar:X:Count$Valid Creature.attacking\n";

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

/// What a resolve said and asked.
struct Outcome
{
    Response::ResponseCode code = Response::RespOk;
    QString refusal;
    bool asked = false;
};

/// One two-player game with a spell script of the test's own.
class Table
{
public:
    explicit Table(const QMap<QString, QString> &scripts)
    {
        rng = &testRng;
        int n = 0;
        DeckList deck;
        for (auto it = scripts.cbegin(); it != scripts.cend(); ++it) {
            server.library.addScript(QStringLiteral("own%1").arg(n++), it.value());
            deck.addCard(it.key(), "main");
        }
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", kForest);
        server.library.addScript("watcher", kWatcher);
        server.library.addTokenScript("zero_bear", "Name:Bear Token\nManaCost:no cost\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addTokenScript("b_0_0_army",
                                      "Name:Army Token\nManaCost:no cost\nColors:black\nTypes:Creature Army\nPT:0/0\n");
        server.library.addTokenScript(
            "b_0_0_zombie_army",
            "Name:Zombie Army Token\nManaCost:no cost\nColors:black\nTypes:Creature Zombie Army\nPT:0/0\n");
        server.library.addTokenScript(
            "u_empower_jace", "Name:Jace Token\nManaCost:no cost\nColors:blue\nTypes:Planeswalker Jace\nLoyalty:0\n");
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n");
        server.library.addTokenScript("w_1_1_spirit",
                                      "Name:Spirit Token\nManaCost:no cost\nTypes:Creature Spirit\nPT:1/1\n");
        server.library.addTokenScript("incubator_c_0_0_a_phyrexian",
                                      "Name:Incubator Token\nManaCost:no cost\nTypes:Artifact Incubator\n"
                                      "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Phyrexian Token\n"
                                      "ManaCost:no cost\nTypes:Artifact Creature Phyrexian\nPT:0/0\n");
        deck.addCard("Test Watcher", "main");
        for (int i = 0; i < 8; ++i) {
            deck.addCard("Test Bear", "main");
        }
        for (int i = 0; i < 20; ++i) {
            deck.addCard("Forest", "main");
        }
        const std::string list = deck.writeToString_Native().toStdString();
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 20,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            Command_DeckSelect cmd;
            cmd.set_deck(list);
            GameEventStorage ges;
            EXPECT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        EXPECT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        game->setActivePhase(3); // first main phase
    }

    ~Table()
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    static Server_CardZone *zone(Server_Player *player, const QString &name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from library or hand to @p to and returns it.
    Server_Card *put(int seat, const QString &name, const char *to = ZoneNames::TABLE)
    {
        Server_Player *player = players[seat];
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void giveCounters(Server_Card *card, const QString &type, int n)
    {
        card->setCounter(card->counterIdForType(type), n);
    }

    void arrow(const Server_Card *spell, Server_Card *target, Server_Player *player = nullptr)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target ? target->getZone()->getPlayer()->getPlayerId() : player->getPlayerId());
        if (target) {
            cmd.set_target_zone(target->getZone()->getName().toStdString());
            cmd.set_target_card_id(target->getId());
        }
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }

    Outcome send(const GameCommand &command)
    {
        Outcome out;
        GameEventStorage ges;
        out.code = players[0]->processGameCommand(command, rc, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                out.refusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
            out.asked = out.asked || event.HasExtension(Event_PromptRequest::ext);
        }
        ges.sendToGame(game);
        return out;
    }

    Outcome resolve(const Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(command);
    }

    Outcome undo()
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(command);
    }

    /// The triggers offered on both stacks.
    int offers() const
    {
        int n = 0;
        for (Server_Player *player : players) {
            for (const Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
                n += card->isOfferedTrigger() ? 1 : 0;
            }
        }
        return n;
    }

    /// Everything a resolve could change, without the resolving card @p except itself.
    QStringList state(const Server_Card *except) const
    {
        QStringList out;
        for (Server_Player *player : players) {
            for (const Server_Counter *counter : player->getCounters()) {
                out.append(QStringLiteral("%1 %2=%3")
                               .arg(player->getPlayerName(), counter->getName())
                               .arg(counter->getCount()));
            }
            for (Server_CardZone *each : player->getZones()) {
                for (const Server_Card *card : each->getCards()) {
                    if (card == except) {
                        continue;
                    }
                    QStringList counters;
                    for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
                        counters.append(QStringLiteral("%1:%2").arg(it.key()).arg(it.value()));
                    }
                    out.append(QStringLiteral("%1/%2/%3#%4 %5 %6 [%7]")
                                   .arg(player->getPlayerName(), each->getName(), card->getName())
                                   .arg(card->getId())
                                   .arg(card->getPT(), card->getTapped() ? "tapped" : "", counters.join(',')));
                }
            }
        }
        out.append(QStringLiteral("buffs %1, duties %2, effects %3")
                       .arg(game->getEotBuffs().size())
                       .arg(game->getEndStepDuties().size())
                       .arg(game->getEffectStatics().size()));
        return out;
    }

    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};
};

QString apiOf(const ZeroRow &row)
{
    return *row.api ? QString::fromLatin1(row.api) : QString::fromLatin1(row.link).section(' ', 0, 0);
}

/// A resolve of @p row's link with X as @p xLine on a board of two bears (the first with three +1/+1 counters).
void runRow(const ZeroRow &row, const QString &xLine, const std::function<void(Table &, Server_Card *)> &check)
{
    const QString script = QStringLiteral("Name:Test Zero\nManaCost:1\nTypes:Sorcery\nA:SP$ %1\n%2%3")
                               .arg(QString::fromLatin1(row.link), xLine, QString::fromLatin1(row.svars));
    Table table({{QStringLiteral("Test Zero"), script}});
    Server_Card *first = table.put(0, "Test Bear");
    Server_Card *second = table.put(0, "Test Bear");
    table.put(0, "Test Watcher");
    table.put(0, "Test Bear", ZoneNames::GRAVE);
    table.put(0, "Test Bear", ZoneNames::HAND);
    Server_Card *land = table.put(0, "Forest");
    Server_Card *spell = table.put(0, "Test Zero", ZoneNames::STACK);
    ASSERT_TRUE(first && second && land && spell);
    land->setTapped(true);
    Table::giveCounters(first, QStringLiteral("P1P1"), 3);
    GameEventStorage ges;
    table.game->recomputeStatics(ges);
    for (const char *t = row.targets; *t; ++t) {
        table.arrow(spell, *t == 'b' ? first : *t == 'm' ? second : nullptr, table.players[1]);
    }
    check(table, spell);
}

// Every effect API has a row above or a reason why it has no amount that can come to 0.
TEST(ZeroAmountGuard, EveryEffectApiIsCovered)
{
    QSet<QString> known;
    for (const QString &api : rules::effectApis() + EffectHandlerRegistry::instance().apis()) {
        known.insert(api);
    }
    QSet<QString> listed;
    for (const ZeroRow &row : kRows) {
        listed.insert(apiOf(row));
    }
    for (const QStringList &apis : withoutAmount()) {
        for (const QString &api : apis) {
            EXPECT_FALSE(listed.contains(api)) << api.toStdString() << " is listed twice";
            listed.insert(api);
        }
    }
    for (const QString &api : known) {
        EXPECT_TRUE(listed.contains(api))
            << api.toStdString()
            << ": add a row with an amount of 0 to kRows, or name why it has no amount in withoutAmount()";
    }
    for (const QString &api : listed) {
        EXPECT_TRUE(known.contains(api)) << api.toStdString() << " is no effect API any more";
    }
}

TEST(ZeroAmountGuard, AKnownZeroResolves)
{
    for (const ZeroRow &row : kRows) {
        SCOPED_TRACE(row.link);
        if (apiOf(row) == QLatin1String("ExchangeLifeVariant")) {
            continue; // an activated ability of a permanent: TreeOfRedemption below
        }
        runRow(row, QString::fromLatin1(kZeroX), [&](Table &table, Server_Card *spell) {
            const QStringList before = table.state(spell);
            const Outcome done = table.resolve(spell);
            EXPECT_EQ(done.code, Response::RespOk);
            EXPECT_EQ(done.refusal.toStdString(), "");
            if (row.does == Does::Acts || done.code != Response::RespOk) {
                return;
            }
            EXPECT_FALSE(done.asked) << "nobody is asked about nothing";
            EXPECT_EQ(table.offers(), 0) << "a zero sets off no trigger";
            EXPECT_EQ(table.state(spell).join('\n').toStdString(), before.join('\n').toStdString());
            EXPECT_EQ(table.undo().code, Response::RespOk);
            EXPECT_EQ(table.state(spell).join('\n').toStdString(), before.join('\n').toStdString());
            EXPECT_TRUE(Table::zone(table.players[0], ZoneNames::STACK)->getCards().contains(spell));
        });
    }
}

// An amount that can't be worked out is never taken for a 0: refused, with a reason that says something.
TEST(ZeroAmountGuard, AnUnknownAmountIsStillRefused)
{
    for (const ZeroRow &row : kRows) {
        SCOPED_TRACE(row.link);
        const QString text = QString::fromLatin1(row.link) + QString::fromLatin1(row.svars);
        if (!text.contains(QLatin1String("$ X")) && !text.contains(QLatin1String("$ +X"))) {
            continue;
        }
        runRow(row, QStringLiteral("SVar:X:Sacrificed$CardPower\n"), [&](Table &table, Server_Card *spell) {
            const QStringList before = table.state(spell);
            const Outcome done = table.resolve(spell);
            EXPECT_NE(done.code, Response::RespOk);
            EXPECT_FALSE(done.refusal.isEmpty());
            EXPECT_FALSE(done.refusal.contains(QLatin1String("()"))) << done.refusal.toStdString();
            EXPECT_EQ(table.state(spell).join('\n').toStdString(), before.join('\n').toStdString());
        });
    }
}

// The watcher really watches: an amount of 1 sets it off.
TEST(ZeroAmountGuard, AnAmountOfOneSetsOffTheWatcher)
{
    const ZeroRow rows[] = {{"GainLife | LifeAmount$ X", ""},
                            {"LoseLife | Defined$ You | LifeAmount$ X", ""},
                            {"PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ X", "b"},
                            {"DealDamage | ValidTgts$ Player | NumDmg$ X", "o"},
                            {"Draw | NumCards$ X", ""}};
    for (const ZeroRow &row : rows) {
        SCOPED_TRACE(row.link);
        runRow(row, QStringLiteral("SVar:X:Number$1\n"), [&](Table &table, Server_Card *spell) {
            const Outcome done = table.resolve(spell);
            EXPECT_EQ(done.code, Response::RespOk) << done.refusal.toStdString();
            EXPECT_EQ(table.offers(), 1);
        });
    }
}

// A link that remembers its amount remembers a known 0, so the next link reads 0 instead of refusing.
TEST(ZeroAmountGuard, ARememberedZeroIsKnown)
{
    const char *svars = "SVar:DBGain:DB$ GainLife | LifeAmount$ Y\nSVar:Y:Remembered$Amount\n";
    const ZeroRow rows[] = {
        {"RemoveCounter | Choices$ Creature | CounterType$ P1P1 | CounterNum$ X | RememberAmount$ True | "
         "SubAbility$ DBGain",
         "", Does::Nothing, svars},
        {"RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ X | RememberRemoved$ True | "
         "SubAbility$ DBGain",
         "b", Does::Nothing, svars},
        {"MoveCounter | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2 | CounterType$ P1P1 | CounterNum$ X | "
         "RememberAmount$ True | SubAbility$ DBGain",
         "bm", Does::Nothing, svars},
        {"PutCounter | Defined$ You | CounterType$ ENERGY | CounterNum$ X | RememberAmount$ True | SubAbility$ DBGain",
         "", Does::Nothing, svars},
    };
    for (const ZeroRow &row : rows) {
        SCOPED_TRACE(row.link);
        runRow(row, QString::fromLatin1(kZeroX), [&](Table &table, Server_Card *spell) {
            const QStringList before = table.state(spell);
            const Outcome done = table.resolve(spell);
            EXPECT_EQ(done.code, Response::RespOk) << done.refusal.toStdString();
            EXPECT_EQ(table.offers(), 0);
            EXPECT_EQ(table.state(spell).join('\n').toStdString(), before.join('\n').toStdString());
        });
    }
}

// Connive 0: nothing is drawn, discarded or put on, but the creature connived (CR 701.50b).
TEST(ZeroAmountGuard, ConniveZeroOnlyConnives)
{
    runRow({"Connive | ValidTgts$ Creature | ConniveNum$ X", "b"}, QString::fromLatin1(kZeroX),
           [](Table &table, Server_Card *spell) {
               const int hand = Table::zone(table.players[0], ZoneNames::HAND)->getCards().size();
               const Outcome done = table.resolve(spell);
               ASSERT_EQ(done.code, Response::RespOk) << done.refusal.toStdString();
               EXPECT_FALSE(done.asked);
               EXPECT_EQ(Table::zone(table.players[0], ZoneNames::HAND)->getCards().size(), hand);
               EXPECT_EQ(table.offers(), 1) << "the Connives trigger alone";
           });
}

// `WithCountersAmount$ X` at 0: the card is moved and enters with no counters.
TEST(ZeroAmountGuard, AMassMoveWithZeroCountersStillMoves)
{
    runRow({"ChangeZoneAll | ChangeType$ Creature.YouOwn | Origin$ Graveyard | Destination$ Battlefield | "
            "WithCountersType$ P1P1 | WithCountersAmount$ X",
            ""},
           QString::fromLatin1(kZeroX), [](Table &table, Server_Card *spell) {
               const int bears = Table::zone(table.players[0], ZoneNames::TABLE)->getCards().size();
               const Outcome done = table.resolve(spell);
               ASSERT_EQ(done.code, Response::RespOk) << done.refusal.toStdString();
               EXPECT_EQ(Table::zone(table.players[0], ZoneNames::TABLE)->getCards().size(), bears + 1);
               EXPECT_EQ(table.offers(), 0) << "no counter was put on";
           });
}

// A replacement body whose amount is 0: the event is still replaced (the damage prevented) and the body does nothing.
TEST(ZeroAmountGuard, AReplacementBodyWithAZeroAmount)
{
    const char *bodies[] = {
        "DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X",
        "DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X",
        "DB$ DealDamage | Defined$ ReplacedSourceController | NumDmg$ X",
    };
    for (const char *body : bodies) {
        SCOPED_TRACE(body);
        const QString hydra =
            QStringLiteral(
                "Name:Test Hydra\nManaCost:3 G\nTypes:Creature Hydra\nPT:7/7\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Body "
                "| PreventionEffect$ True\nSVar:Body:%1\n%2")
                .arg(QString::fromLatin1(body), QStringLiteral("SVar:X:ReplaceCount$DamageAmount/Minus.5\n"));
        Table table(
            {{QStringLiteral("Test Hydra"), hydra},
             {QStringLiteral("Test Bolt"), QStringLiteral("Name:Test Bolt\nManaCost:R\nTypes:Instant\n"
                                                          "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n")}});
        Server_Card *target = table.put(0, "Test Hydra");
        table.put(0, "Test Watcher");
        Server_Card *bolt = table.put(0, "Test Bolt", ZoneNames::STACK);
        ASSERT_TRUE(target && bolt);
        Table::giveCounters(target, QStringLiteral("P1P1"), 2);
        GameEventStorage ges;
        table.game->recomputeStatics(ges);
        table.arrow(bolt, target);
        const QStringList before = table.state(bolt);
        const Outcome done = table.resolve(bolt);
        ASSERT_EQ(done.code, Response::RespOk) << done.refusal.toStdString();
        EXPECT_EQ(table.offers(), 0);
        EXPECT_EQ(table.state(bolt).join('\n').toStdString(), before.join('\n').toStdString());
    }
}

/// The real script when the Forge scripts are there, else the same lines.
QString treeScript()
{
    QFile file(QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER") + "/t/tree_of_redemption.txt");
    if (file.open(QIODevice::ReadOnly)) {
        return QString::fromUtf8(file.readAll());
    }
    return QStringLiteral("Name:Tree of Redemption\nManaCost:3 G\nTypes:Creature Plant\nPT:0/13\nK:Defender\n"
                          "A:AB$ ExchangeLifeVariant | Cost$ T | Defined$ You | Mode$ Toughness\n");
}

// Equal numbers are exchanged: the ability resolves, nothing changes and no life is gained or lost.
TEST(ZeroAmountGuard, TreeOfRedemptionAtItsOwnToughness)
{
    Table table({{QStringLiteral("Tree of Redemption"), treeScript()}});
    Server_Card *tree = table.put(0, "Tree of Redemption");
    table.put(0, "Test Watcher");
    ASSERT_NE(tree, nullptr);
    for (Server_Counter *counter : table.players[0]->getCounters()) {
        if (counter->getName() == QLatin1String("life")) {
            counter->setCount(13);
        }
    }
    ASSERT_EQ(table.players[0]->getLifeTotal(), 13);
    GameEventStorage ges;
    table.game->recomputeStatics(ges);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(tree->getId());
    cmd->set_ability_index(0);
    ASSERT_EQ(table.send(command).code, Response::RespOk);
    const QList<Server_Card *> stack = Table::zone(table.players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    const Outcome done = table.resolve(stack.first());
    ASSERT_EQ(done.code, Response::RespOk) << done.refusal.toStdString();
    EXPECT_EQ(table.players[0]->getLifeTotal(), 13);
    EXPECT_TRUE(table.game->getEotBuffs().isEmpty());
    EXPECT_EQ(table.offers(), 0) << "no life was gained or lost";
}

// The source guard: a condition that refuses both an unreadable amount and a 0 brings the bug back. readCount() keeps
// them apart.
TEST(ZeroAmountGuard, NoArmMixesUnreadableWithZero)
{
    // file name, and how many such conditions it may hold; why
    const QMap<QString, int> allowed = {
        {QStringLiteral("server_etb_counters.cpp"), 1}, // skips the counters of a permanent that enters; no refusal
        {QStringLiteral("zone_handler.cpp"), 1},        // MinTotalCMC$ is a threshold to reach, not an amount to do
    };
    const QString root = QStringLiteral(COCKATRICE_SOURCE_DIR) +
                         QStringLiteral("/libcockatrice_network/libcockatrice/network/server/remote/game");
    static const QRegularExpression read(
        QStringLiteral("!\\s*(?:effectsupport::)?(?:amountOf|evalAmount)\\s*\\([^;{]*"));
    static const QRegularExpression zero(QStringLiteral("\\|\\|\\s*\\(?\\s*[\\w.]+\\s*(?:<=\\s*0|<\\s*1|==\\s*0)\\b"));
    QMap<QString, int> found;
    int files = 0;
    QDirIterator it(root, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QFile file(it.next());
        ASSERT_TRUE(file.open(QIODevice::ReadOnly));
        ++files;
        const QString text = QString::fromUtf8(file.readAll());
        for (auto match = read.globalMatch(text); match.hasNext();) {
            if (zero.match(match.next().captured(0)).hasMatch()) {
                ++found[QFileInfo(file).fileName()];
            }
        }
    }
    EXPECT_GT(files, 50) << "the sources were not found under " << root.toStdString();
    for (auto each = found.cbegin(); each != found.cend(); ++each) {
        EXPECT_LE(each.value(), allowed.value(each.key(), 0))
            << each.key().toStdString() << ": read the amount with effectsupport::readCount() and let 0 do nothing";
    }
}

} // namespace
