/** @file morph_test.cpp
 *  @brief Tests for KW-MORPH: `K:Morph:<cost>` and `K:Disguise:<cost>`. A face-down spell of such a card costs {3}, a
 *         face-down permanent is a 2/2, and Command_FlipCard pay_cost turns it face up for its cost (undone with
 *         Command_UndoMana). Real Forge scripts are read from FORGE_CARDSFOLDER.
 *  @ingroup Tests
 *  Grouped test: the shared `RNG_Abstract *rng = nullptr;` comes from the group.
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_lost_abilities.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/event_flip_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


namespace
{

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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"lifemorph", "Name:Test Life Morph\nManaCost:3 B\nTypes:Creature Horror\nPT:3/3\nK:Morph:PayLife<4>\n"},
    {"megamorph", "Name:Test Mega Morph\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Megamorph:1 G\n"},
    {"discardmorph", "Name:Test Discard Morph\nManaCost:3 R\nTypes:Creature Goblin\nPT:3/3\nK:Morph:Discard<1/Card>\n"},
    {"disguise", "Name:Test Disguise\nManaCost:3 G\nTypes:Creature Elf\nPT:3/3\nK:Disguise:1 G\n"},
    {"morphtax", "Name:Test Morph Tax\nManaCost:1 W\nTypes:Creature Cleric\nPT:1/2\nK:Morph:1\n"
                 "S:Mode$ RaiseCost | ValidCard$ Creature.faceDown | ValidSpell$ Static.MorphUp | Amount$ 2\n"},
    // Grant a cost static to each creature you control. A card without a script may or may not be a creature.
    {"spelllender", "Name:Test Spell Lender\nManaCost:1\nTypes:Artifact\n"
                    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Cheap\n"
                    "SVar:Cheap:Mode$ ReduceCost | ValidCard$ Creature | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"morphlender", "Name:Test Morph Lender\nManaCost:1\nTypes:Artifact\n"
                    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Dear\n"
                    "SVar:Dear:Mode$ RaiseCost | ValidCard$ Creature.faceDown | ValidSpell$ Static.MorphUp | "
                    "Amount$ 2\n"},
    {"morphaid", "Name:Test Morph Aid\nManaCost:2\nTypes:Artifact\n"
                 "S:Mode$ ReduceCost | ValidCard$ Creature.faceDown | ValidSpell$ Static.MorphUp | Activator$ You | "
                 "Amount$ 1\n"},
    // #4101: effect-granted self cost statics on a card in hand that can't be judged for a face-down spell.
    {"handtargetcost", "Name:Test Hand Target Cost\nManaCost:1\nTypes:Sorcery\n"
                       "A:SP$ AnimateAll | ValidCards$ Creature.YouOwn | Zone$ Hand | staticAbilities$ Cost | "
                       "Duration$ Perpetual\n"
                       "SVar:Cost:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | ValidSpell$ "
                       "Spell.IsTargeting Valid Creature | Amount$ 1 | EffectZone$ All\n"},
    {"handfacedowncost", "Name:Test Hand Face-Down Cost\nManaCost:1\nTypes:Sorcery\n"
                         "A:SP$ AnimateAll | ValidCards$ Creature.YouOwn | Zone$ Hand | staticAbilities$ Cost | "
                         "Duration$ Perpetual\n"
                         "SVar:Cost:Mode$ ReduceCost | ValidCard$ Card.Self | Type$ Spell | ValidSpell$ "
                         "Spell.isCastFaceDown+IsTargeting Valid Creature | Amount$ 1 | EffectZone$ All\n"},
    // Humility and March of the Machines: March's type grant makes it unclear whether an artifact keeps its abilities.
    {"humility",
     "Name:Test Humility\nManaCost:2 W W\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1 | RemoveAllAbilities$ True\n"},
    {"march", "Name:Test March\nManaCost:3 U\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Artifact.nonCreature | AddType$ Creature | SetPower$ AffectedX | "
              "SetToughness$ AffectedX\nSVar:AffectedX:Count$CardManaCost\n"},
    // Dream Chisel, behind a line that doesn't name the face-down cast.
    {"chisel", "Name:Test Chisel\nManaCost:2\nTypes:Artifact\n"
               "S:Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Amount$ 1\n"
               "S:Mode$ ReduceCost | ValidCard$ Creature | ValidSpell$ Spell.isCastFaceDown | Activator$ You | "
               "Type$ Spell | Amount$ 1\n"},
    {"taxrock", "Name:Test Tax Rock\nManaCost:2\nTypes:Artifact\n"
                "S:Mode$ RaiseCost | ValidCard$ Card | Type$ Spell | Amount$ 1\n"},
    {"hardened_scales",
     "Name:Hardened Scales\nManaCost:G\nTypes:Enchantment\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
     "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters\n"
     "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
     "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"doubling_season",
     "Name:Doubling Season\nManaCost:4 G\nTypes:Enchantment\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
     "EffectOnly$ True | ReplaceWith$ DoubleCounters\n"
     "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\nSVar:Y:ReplaceCount$CounterNum/Twice\n"},
    {"vorinclex",
     "Name:Vorinclex, Monstrous Raider\nManaCost:4 G G\nTypes:Legendary Creature Phyrexian Praetor\nPT:6/6\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ You | ValidObject$ "
     "Permanent.inZoneBattlefield,Player | ReplaceWith$ DoubleCounters\n"
     "SVar:DoubleCounters:DB$ ReplaceCounter | ValidSource$ You | Amount$ X\n"
     "SVar:X:ReplaceCount$CounterNum/Twice\n"
     "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidSource$ Opponent | ValidObject$ "
     "Permanent.inZoneBattlefield,Player | ReplaceWith$ HalfCounters\n"
     "SVar:HalfCounters:DB$ ReplaceCounter | ValidSource$ Opponent | Amount$ Y\n"
     "SVar:Y:ReplaceCount$CounterNum/HalfDown\n"},
    // A line the server can't apply: the cause is one it can't read.
    {"oddline", "Name:Test Odd Line\nManaCost:2\nTypes:Artifact\n"
                "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
                "ReplaceWith$ Odd\nSVar:Odd:DB$ RollDice | Sides$ 6\n"},
};

/// The real script of @p file ("f/fierce_guardianship.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"e/exalted_angel.txt", "exalted angel"},
    {"a/alley_assailant.txt", "alley assailant"},
    {"b/boreal_elemental.txt", "boreal elemental"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear",       "Test Life Morph",  "Test Mega Morph",       "Test Discard Morph",
          "Exalted Angel",   "Alley Assailant",  "Test Disguise",         "Test Morph Tax",
          "Test Morph Tax",  "Test Morph Aid",   "Test Spell Lender",     "Test Morph Lender",
          "Test Unscripted", "Hardened Scales",  "Doubling Season",       "Vorinclex, Monstrous Raider",
          "Test Odd Line",   "Boreal Elemental", "Test Hand Target Cost", "Test Hand Face-Down Cost",
          "Test Humility",   "Test March",       "Test Chisel",           "Test Tax Rock"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Plains", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    int kicks = -1; ///< times kicked; negative sends none
    bool alt = false;
    bool buyback = false;
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class MorphTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame(bool commander = false, bool automate = true)
    {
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
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
        }
        if (p.alt) {
            cmd.set_alt_cost(true);
        }
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Moves every card called @p name out of the hand of @p player into the library.
    static void emptyHandOf(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                move(player, card, ZoneNames::HAND, ZoneNames::DECK);
            }
        }
    }

    /// Answers the open prompt with option @p index, or cancels it when negative.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("e/exalted_angel.txt").isEmpty()) {                                                          \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

/// Casts @p name onto the stack and returns the spell.
#define CAST(spell, name, p) Server_Card *spell = put(p, name, ZoneNames::STACK); ASSERT_NE(spell, nullptr)


/// Moves @p card between the sender's zones as a client's Command_MoveCard does, face down when asked.
static Response::ResponseCode moveByCommand(Server_Player *p, Server_Card *card, const char *from, const char *to,
                                            bool faceDown)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(p->getPlayerId());
    cmd->set_start_zone(from);
    auto *moved = cmd->mutable_cards_to_move()->add_card();
    moved->set_card_id(card->getId());
    moved->set_face_down(faceDown);
    cmd->set_target_player_id(p->getPlayerId());
    cmd->set_target_zone(to);
    cmd->set_x(qstrcmp(to, ZoneNames::STACK) == 0 ? -1 : 0);
    cmd->set_y(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    return p->processGameCommand(command, rc, ges);
}

/// Sends Command_FlipCard face up for @p card on the sender's battlefield, paying its cost when @p payCost is set.
/// The reasons of the log notices it sent are added to @p said; the whole event list is kept in @p events when given.
static Response::ResponseCode turnFaceUp(Server_Player *p,
                                         Server_Card *card,
                                         bool payCost,
                                         QStringList *said = nullptr,
                                         GameEventStorage *events = nullptr)
{
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_FlipCard::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(card->getId());
    cmd->set_face_down(false);
    cmd->set_pay_cost(payCost);
    ResponseContainer rc(0);
    GameEventStorage local;
    GameEventStorage &ges = events ? *events : local;
    const Response::ResponseCode code = p->processGameCommand(command, rc, ges);
    for (const auto *item : ges.getGameEventList()) {
        if (said && item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
            said->append(QString::fromStdString(item->getGameEvent().GetExtension(Event_GameLogNotice::ext).reason()));
        }
    }
    return code;
}

/// The log notices of @p type in @p ges, in the order they were sent.
static QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

/// Every word the payment reply and its public COST_PAID note said.
static QString paymentSaid(const Paid &paid, const GameEventStorage &ges)
{
    QStringList lines;
    for (const std::string &issue : paid.response.issues()) {
        lines << QString::fromStdString(issue);
    }
    for (const Event_GameLogNotice &notice : noticesOf(ges, Event_GameLogNotice::COST_PAID)) {
        lines << QString::fromStdString(notice.reason());
    }
    return lines.join(QLatin1Char('\n'));
}

/// Finds the card called @p name in the hand or library of @p p, moves it to hand and returns it.
static Server_Card *inHand(Server_Player *p, const QString &name)
{
    for (Server_Card *card : p->getZones().value(ZoneNames::HAND)->getCards()) {
        if (card->getName() == name) {
            return card;
        }
    }
    return nullptr;
}

static QList<Server_Card *> offers(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

#define NEED_MORPH_SCRIPTS()                                                                                           \
    if (realScript("e/exalted_angel.txt").isEmpty() || realScript("a/alley_assailant.txt").isEmpty()) {               \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

} // namespace

/// Casts @p name face down from hand and lets it enter the battlefield face down; returns the permanent.
#define MORPH_ONTO_TABLE(card, name, p)                                                                                \
    Server_Card *card = put(p, name, ZoneNames::HAND);                                                                 \
    ASSERT_NE(card, nullptr);                                                                                          \
    ASSERT_EQ(moveByCommand(p, card, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);                      \
    ASSERT_TRUE(card->getFaceDown());                                                                                  \
    ASSERT_EQ(moveByCommand(p, card, ZoneNames::STACK, ZoneNames::TABLE, true), Response::RespOk);                     \
    ASSERT_TRUE(card->getFaceDown())

// A face-down spell of a card with Morph is priced {3}, not its mana cost or morph cost.
TEST_F(MorphTest, FaceDownMorphSpellCostsThree)
{
    NEED_MORPH_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    Server_Card *angel = put(p, "Exalted Angel", ZoneNames::HAND);
    ASSERT_NE(angel, nullptr);
    ASSERT_EQ(moveByCommand(p, angel, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    ASSERT_TRUE(angel->getFaceDown());
    setPool(p, "x", 3);
    GameEventStorage ges;
    const Paid paid = pay(p, angel, ges);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.hasIssueContaining("face-down spell"));
    EXPECT_EQ(pool(p, "x"), 0);
    // Undoing the payment refunds it.
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_EQ(pool(p, "x"), 3);
}

// Disguise is priced the same way.
TEST_F(MorphTest, FaceDownDisguiseSpellCostsThree)
{
    NEED_MORPH_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    Server_Card *assailant = put(p, "Alley Assailant", ZoneNames::HAND);
    ASSERT_NE(assailant, nullptr);
    ASSERT_EQ(moveByCommand(p, assailant, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    setPool(p, "x", 3);
    GameEventStorage ges;
    const Paid paid = pay(p, assailant, ges);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_EQ(pool(p, "x"), 0);
}

// A face-down spell without Morph or Disguise still isn't priced by the server.
TEST_F(MorphTest, FaceDownSpellWithoutMorphIsNotPriced)
{
    NEED_MORPH_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(moveByCommand(p, bear, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    setPool(p, "x", 3);
    GameEventStorage ges;
    pay(p, bear, ges);
    EXPECT_EQ(pool(p, "x"), 3);
}

// #4101: a cost static that doesn't name the face-down cast (Boreal Elemental's target raise) must not put the flat
// {3} in doubt, though it can't be judged without targets: it would read the hidden face.
TEST_F(MorphTest, UnrelatedCostStaticDoesNotPutFaceDownMorphSpellInDoubt)
{
    NEED_MORPH_SCRIPTS();
    if (realScript("b/boreal_elemental.txt").isEmpty()) {
        GTEST_SKIP() << "Boreal Elemental script missing";
    }
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(players[1], "Boreal Elemental"), nullptr);
    Server_Card *angel = put(p, "Exalted Angel", ZoneNames::HAND);
    ASSERT_NE(angel, nullptr);
    ASSERT_EQ(moveByCommand(p, angel, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    ASSERT_TRUE(angel->getFaceDown());
    setPool(p, "x", 3);
    GameEventStorage ges;
    const Paid paid = pay(p, angel, ges);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_FALSE(paid.hasIssueContaining("cost may be changed"));
    EXPECT_FALSE(paid.hasIssueContaining("Boreal Elemental"));
    EXPECT_FALSE(paymentSaid(paid, ges).contains(QStringLiteral("Boreal Elemental")));
    EXPECT_EQ(pool(p, "x"), 0) << "the face-down spell is still paid automatically";
}

// #4101: an effect-granted cost static on the card in hand that doesn't name the face-down cast is not taken over as
// a doubt for the face-down cast, and the spell's hidden name never reaches the reply or the public note.
TEST_F(MorphTest, HandGrantedCostStaticDoesNotLeakFaceDownNameIntoDoubt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *morph = put(p, "Test Mega Morph", ZoneNames::HAND);
    Server_Card *rally = put(p, "Test Hand Target Cost", ZoneNames::STACK);
    ASSERT_NE(morph, nullptr);
    ASSERT_NE(rally, nullptr);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, rally, resolveGes), Response::RespOk);
    EXPECT_FALSE(game->getEotBuffs().isEmpty()) << "the hand cost static was granted";
    ASSERT_EQ(moveByCommand(p, morph, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    ASSERT_TRUE(morph->getFaceDown());
    setPool(p, "x", 3);
    GameEventStorage ges;
    const Paid paid = pay(p, morph, ges);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_FALSE(paid.hasIssueContaining("cost may be changed"));
    EXPECT_EQ(pool(p, "x"), 0) << "the face-down spell is still paid automatically";
    const QString said = paymentSaid(paid, ges);
    EXPECT_FALSE(said.contains(QStringLiteral("Test Mega Morph"))) << said.toStdString();
}

// #4101: even a granted static that names the face-down cast must not put the spell's own name in the doubt note while
// the spell is face down.
TEST_F(MorphTest, HandGrantedFaceDownCostStaticKeepsOwnNameHiddenInDoubt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *morph = put(p, "Test Mega Morph", ZoneNames::HAND);
    Server_Card *rally = put(p, "Test Hand Face-Down Cost", ZoneNames::STACK);
    ASSERT_NE(morph, nullptr);
    ASSERT_NE(rally, nullptr);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, rally, resolveGes), Response::RespOk);
    EXPECT_FALSE(game->getEotBuffs().isEmpty()) << "the hand cost static was granted";
    ASSERT_EQ(moveByCommand(p, morph, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    ASSERT_TRUE(morph->getFaceDown());
    setPool(p, "x", 3);
    GameEventStorage ges;
    const Paid paid = pay(p, morph, ges);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.hasIssueContaining("cost may be changed by a face-down spell"));
    EXPECT_EQ(pool(p, "x"), 3) << "the doubt leaves the payment to the player";
    const QString said = paymentSaid(paid, ges);
    EXPECT_TRUE(said.contains(QStringLiteral("cost may be changed by a face-down spell"))) << said.toStdString();
    EXPECT_FALSE(said.contains(QStringLiteral("Test Mega Morph"))) << said.toStdString();
}

// A permanent whose ability loss is unclear puts a face-down cast in doubt when one of its cost statics names the
// face-down cast (Dream Chisel under Humility and March of the Machines), also behind a line that doesn't.
TEST_F(MorphTest, UnclearAbilityLossOfAFaceDownCostStaticPutsTheFaceDownSpellInDoubt)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Humility"), nullptr);
    ASSERT_NE(put(p, "Test March"), nullptr);
    Server_Card *chisel = put(p, "Test Chisel");
    ASSERT_NE(chisel, nullptr);
    ASSERT_EQ(abilityLossOf(game, server.library, chisel).kind, AbilityLossKind::Unknown);
    Server_Card *morph = put(p, "Test Mega Morph", ZoneNames::HAND);
    ASSERT_NE(morph, nullptr);
    ASSERT_EQ(moveByCommand(p, morph, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    setPool(p, "x", 3);
    GameEventStorage ges;
    const Paid paid = pay(p, morph, ges);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.hasIssueContaining("cost may be changed by Test Chisel"));
    EXPECT_EQ(pool(p, "x"), 3) << "the doubt leaves the payment to the player";
}

// The same unclear loss on a cost static that doesn't name the face-down cast leaves the flat {3} alone.
TEST_F(MorphTest, UnclearAbilityLossOfAnotherCostStaticLeavesTheFaceDownSpellAlone)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Humility"), nullptr);
    ASSERT_NE(put(p, "Test March"), nullptr);
    Server_Card *rock = put(p, "Test Tax Rock");
    ASSERT_NE(rock, nullptr);
    ASSERT_EQ(abilityLossOf(game, server.library, rock).kind, AbilityLossKind::Unknown);
    Server_Card *morph = put(p, "Test Mega Morph", ZoneNames::HAND);
    ASSERT_NE(morph, nullptr);
    ASSERT_EQ(moveByCommand(p, morph, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    setPool(p, "x", 3);
    GameEventStorage ges;
    const Paid paid = pay(p, morph, ges);
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_FALSE(paid.hasIssueContaining("cost may be changed"));
    EXPECT_EQ(pool(p, "x"), 0) << "the face-down spell is still paid automatically";
}

// CR 708.2a: a face-down permanent is a 2/2, whatever its front says.
TEST_F(MorphTest, FaceDownPermanentIsTwoTwo)
{
    NEED_MORPH_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(angel, "Exalted Angel", p);
    EXPECT_EQ(angel->getPT(), QStringLiteral("2/2"));
}

// Turning it face up pays the morph cost from the pool, flips it and gives it its own P/T; undo turns it face down
// again and refunds the mana.
TEST_F(MorphTest, TurnFaceUpPaysMorphCostAndUndoes)
{
    NEED_MORPH_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(angel, "Exalted Angel", p);
    setPool(p, "w", 2);
    setPool(p, "x", 2);
    ASSERT_EQ(turnFaceUp(p, angel, true), Response::RespOk);
    EXPECT_FALSE(angel->getFaceDown());
    EXPECT_EQ(pool(p, "w"), 0);
    EXPECT_EQ(pool(p, "x"), 0);
    EXPECT_EQ(angel->getPT(), QStringLiteral("4/5"));
    const auto turnedKey = qMakePair(angel->getSerial(), angel->getZoneChanges());
    ASSERT_TRUE(game->getTurnHistory() && game->getTurnHistory()->turnedFaceUp.contains(turnedKey));

    GameEventStorage ges;
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_TRUE(angel->getFaceDown());
    EXPECT_FALSE(game->getTurnHistory()->turnedFaceUp.contains(turnedKey)) << "turned back down: not turned up";
    EXPECT_EQ(pool(p, "w"), 2);
    EXPECT_EQ(pool(p, "x"), 2);
}

// Without enough mana the flip is refused and nothing changes.
TEST_F(MorphTest, TurnFaceUpRefusedWithoutMana)
{
    NEED_MORPH_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(angel, "Exalted Angel", p);
    setPool(p, "x", 4);
    EXPECT_NE(turnFaceUp(p, angel, true), Response::RespOk);
    EXPECT_TRUE(angel->getFaceDown());
    EXPECT_EQ(pool(p, "x"), 4);
    // A plain flip (manual play) still works.
    EXPECT_EQ(turnFaceUp(p, angel, false), Response::RespOk);
    EXPECT_FALSE(angel->getFaceDown());
}

// Disguise: paying the disguise cost turns it face up and offers its TurnFaceUp trigger.
TEST_F(MorphTest, TurnFaceUpDisguiseFiresTurnFaceUpTrigger)
{
    NEED_MORPH_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(assailant, "Alley Assailant", p);
    EXPECT_EQ(assailant->getPT(), QStringLiteral("2/2"));
    setPool(p, "b", 2);
    setPool(p, "x", 4);
    ASSERT_EQ(turnFaceUp(p, assailant, true), Response::RespOk);
    EXPECT_FALSE(assailant->getFaceDown());
    EXPECT_EQ(pool(p, "b"), 0);
    EXPECT_EQ(offers(p).size(), 1);
}

// Morph:PayLife<n>: turning it up pays the life, and undo gives it back and turns it face down again.
TEST_F(MorphTest, PayLifeMorphCostIsPaidAndUndone)
{
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(horror, "Test Life Morph", p);
    const int life = p->getLifeTotal();
    ASSERT_EQ(turnFaceUp(p, horror, true), Response::RespOk);
    EXPECT_FALSE(horror->getFaceDown());
    EXPECT_EQ(p->getLifeTotal(), life - 4);
    GameEventStorage ges;
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_TRUE(horror->getFaceDown());
    EXPECT_EQ(p->getLifeTotal(), life);
}

// A morph cost with a card pick (Discard, Sac, Return, Reveal) is not paid by the server yet: it refuses, changes
// nothing and the plain flip still works.
TEST_F(MorphTest, CardPickMorphCostStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(goblin, "Test Discard Morph", p);
    EXPECT_EQ(turnFaceUp(p, goblin, true), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(goblin->getFaceDown());
    EXPECT_EQ(turnFaceUp(p, goblin, false), Response::RespOk);
}

// Megamorph (CR 702.37b): cast face down for {3}, turned up for its cost it gets a +1/+1 counter; undo takes the
// counter off and turns it face down again.
TEST_F(MorphTest, MegamorphTurnUpPutsCounterAndUndoRemovesIt)
{
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(beast, "Test Mega Morph", p);
    setPool(p, "g", 1);
    setPool(p, "x", 1);
    ASSERT_EQ(turnFaceUp(p, beast, true), Response::RespOk);
    EXPECT_FALSE(beast->getFaceDown());
    EXPECT_EQ(beast->getCounter(beast->counterIdForType(QStringLiteral("+1/+1"))), 1);
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(pool(p, "x"), 0);
    GameEventStorage ges;
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_TRUE(beast->getFaceDown());
    EXPECT_EQ(beast->getCounter(beast->counterIdForType(QStringLiteral("+1/+1"))), 0);
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(pool(p, "x"), 1);
}

// #4451: the counter is put like any other, so the lines on the board change how many land, and undo takes exactly
// those off again.
TEST_F(MorphTest, CounterLinesChangeTheMegamorphCounter)
{
    startGame();
    Server_Player *p = players[0];
    struct Case
    {
        const char *card;
        int holder;
        int landing;
    };
    MORPH_ONTO_TABLE(beast, "Test Mega Morph", p);
    const auto plusOne = [&]() { return beast->getCounter(beast->counterIdForType(QStringLiteral("+1/+1"))); };
    for (const Case &each : {Case{"Hardened Scales", 0, 2}, Case{"Doubling Season", 0, 2},
                             Case{"Vorinclex, Monstrous Raider", 1, 0}, Case{"Test Odd Line", 0, 0}}) {
        SCOPED_TRACE(each.card);
        Server_Card *line = put(players[each.holder], each.card);
        ASSERT_NE(line, nullptr);
        setPool(p, "g", 1);
        setPool(p, "x", 1);
        QStringList said;
        ASSERT_EQ(turnFaceUp(p, beast, true, &said), Response::RespOk);
        EXPECT_FALSE(beast->getFaceDown());
        EXPECT_EQ(plusOne(), each.landing);
        GameEventStorage ges;
        ASSERT_EQ(undoMana(p, ges), Response::RespOk);
        EXPECT_TRUE(beast->getFaceDown());
        EXPECT_EQ(plusOne(), 0);
        move(players[each.holder], line, ZoneNames::TABLE, ZoneNames::GRAVE);
    }
}

// A refused Megamorph turn-up (no mana) puts no counter.
TEST_F(MorphTest, MegamorphRefusedWithoutManaPutsNoCounter)
{
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(beast, "Test Mega Morph", p);
    EXPECT_NE(turnFaceUp(p, beast, true), Response::RespOk);
    EXPECT_TRUE(beast->getFaceDown());
    EXPECT_EQ(beast->getCounter(beast->counterIdForType(QStringLiteral("+1/+1"))), 0);
}

// A face-down Megamorph spell costs {3} like any Morph.
TEST_F(MorphTest, FaceDownMegamorphSpellCostsThree)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *beast = put(p, "Test Mega Morph", ZoneNames::HAND);
    ASSERT_NE(beast, nullptr);
    ASSERT_EQ(moveByCommand(p, beast, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    setPool(p, "x", 3);
    GameEventStorage ges;
    EXPECT_EQ(pay(p, beast, ges).code, Response::RespOk);
    EXPECT_EQ(pool(p, "x"), 0);
}

// Automation off: pay_cost is refused, the plain flip works.
TEST_F(MorphTest, AutomationOffPaysNothing)
{
    NEED_MORPH_SCRIPTS();
    startGame(false, false);
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(angel, "Exalted Angel", p);
    EXPECT_EQ(turnFaceUp(p, angel, true), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(angel->getFaceDown());
    EXPECT_EQ(turnFaceUp(p, angel, false), Response::RespOk);
    EXPECT_FALSE(angel->getFaceDown());
}

// Zone change: a turned-up card that leaves and comes back face down is a 2/2 again (nothing is remembered).
TEST_F(MorphTest, ZoneChangeForgetsFaceUp)
{
    NEED_MORPH_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(angel, "Exalted Angel", p);
    setPool(p, "w", 2);
    setPool(p, "x", 2);
    ASSERT_EQ(turnFaceUp(p, angel, true), Response::RespOk);
    ASSERT_EQ(moveByCommand(p, angel, ZoneNames::TABLE, ZoneNames::HAND, false), Response::RespOk);
    Server_Card *again = inHand(p, "Exalted Angel");
    ASSERT_NE(again, nullptr);
    ASSERT_EQ(moveByCommand(p, again, ZoneNames::HAND, ZoneNames::TABLE, true), Response::RespOk);
    EXPECT_TRUE(again->getFaceDown());
    EXPECT_EQ(again->getPT(), QStringLiteral("2/2"));
    // The old payment no longer undoes (its permanent left).
    GameEventStorage ges;
    EXPECT_NE(undoMana(p, ges), Response::RespOk);
}

// #2564: "All morph costs cost {2} more" is charged by the turn-face-up payment, whoever controls the static, and
// undo refunds the whole price.
TEST_F(MorphTest, RaisedMorphCostIsChargedAndUndone)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(players[1], "Test Morph Tax"), nullptr);
    MORPH_ONTO_TABLE(beast, "Test Mega Morph", p); // Megamorph {1}{G}: a megamorph cost is a morph cost
    setPool(p, "g", 1);
    setPool(p, "x", 2);
    QStringList refused;
    EXPECT_NE(turnFaceUp(p, beast, true, &refused), Response::RespOk) << "{1}{G} plus {2} is one more than the pool";
    EXPECT_TRUE(refused.join('\n').contains("changed by Test Morph Tax")) << refused.join('\n').toStdString();
    EXPECT_FALSE(refused.join('\n').contains("Mega Morph")) << "the card is still hidden";
    EXPECT_TRUE(beast->getFaceDown());
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(pool(p, "x"), 2);

    setPool(p, "x", 4);
    QStringList said;
    GameEventStorage events;
    ASSERT_EQ(turnFaceUp(p, beast, true, &said, &events), Response::RespOk);
    EXPECT_TRUE(said.join('\n').contains("changed by Test Morph Tax")) << said.join('\n').toStdString();
    // The paid notice names the card (face up by then) and comes after the flip that showed it.
    const auto paid = noticesOf(events, Event_GameLogNotice::COST_PAID);
    ASSERT_EQ(paid.size(), 1);
    EXPECT_EQ(paid.first().card_name(), "Test Mega Morph");
    int flipAt = -1;
    int paidAt = -1;
    const auto &sent = events.getGameEventList();
    for (int i = 0; i < sent.size(); ++i) {
        const GameEvent &event = sent[i]->getGameEvent();
        if (event.HasExtension(Event_FlipCard::ext)) {
            flipAt = i;
        }
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COST_PAID) {
            paidAt = i;
        }
    }
    ASSERT_NE(flipAt, -1) << "the turn-up was announced";
    ASSERT_NE(paidAt, -1);
    EXPECT_LT(flipAt, paidAt) << "the card is named only after the flip showed it";
    EXPECT_FALSE(beast->getFaceDown());
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(pool(p, "x"), 1);
    GameEventStorage ges;
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_TRUE(beast->getFaceDown());
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(pool(p, "x"), 4);
}

// Two such statics add up, and one that has left the battlefield no longer counts.
TEST_F(MorphTest, RaisedMorphCostsAddUpAndEndWithTheirSource)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *first = put(p, "Test Morph Tax");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(put(players[1], "Test Morph Tax"), nullptr);
    MORPH_ONTO_TABLE(beast, "Test Mega Morph", p);
    setPool(p, "g", 1);
    setPool(p, "x", 4);
    QStringList refused;
    EXPECT_NE(turnFaceUp(p, beast, true, &refused), Response::RespOk);
    EXPECT_EQ(refused.join('\n').count("Test Morph Tax"), 1) << "two copies are named once";
    setPool(p, "x", 6);
    GameEventStorage events;
    ASSERT_EQ(turnFaceUp(p, beast, true, nullptr, &events), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(pool(p, "x"), 1);
    const auto paid = noticesOf(events, Event_GameLogNotice::COST_PAID);
    ASSERT_EQ(paid.size(), 1);
    EXPECT_EQ(QString::fromStdString(paid.first().reason()).count("Test Morph Tax"), 1) << "two copies are named once";
    GameEventStorage ges;
    ASSERT_EQ(undoMana(p, ges), Response::RespOk);
    move(p, first, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_EQ(turnFaceUp(p, beast, true), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(pool(p, "x"), 3);
}

// A morph cost without mana is raised too: the mana is owed beside the life.
TEST_F(MorphTest, RaisedLifeMorphCostOwesTheManaToo)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Morph Tax"), nullptr);
    MORPH_ONTO_TABLE(horror, "Test Life Morph", p);
    const int life = p->getLifeTotal();
    EXPECT_NE(turnFaceUp(p, horror, true), Response::RespOk);
    EXPECT_TRUE(horror->getFaceDown());
    EXPECT_EQ(p->getLifeTotal(), life);
    setPool(p, "x", 2);
    ASSERT_EQ(turnFaceUp(p, horror, true), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life - 4);
    EXPECT_EQ(pool(p, "x"), 0);
}

// `Activator$ You`: the reduction is for its controller's morphs only.
TEST_F(MorphTest, ReducedMorphCostIsForTheStaticsControllerOnly)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Morph Aid"), nullptr);
    for (Server_Player *p : players) {
        MORPH_ONTO_TABLE(beast, "Test Mega Morph", p);
        setPool(p, "g", 1);
        setPool(p, "x", 1);
        ASSERT_EQ(turnFaceUp(p, beast, true), Response::RespOk);
        EXPECT_EQ(pool(p, "g"), 0);
        EXPECT_EQ(pool(p, "x"), p == players[0] ? 1 : 0);
    }
}

// A disguise cost and a cloaked creature's mana cost are not morph costs.
TEST_F(MorphTest, RaisedMorphCostLeavesDisguiseAndCloakAlone)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Morph Tax"), nullptr);
    MORPH_ONTO_TABLE(elf, "Test Disguise", p);
    setPool(p, "g", 1);
    setPool(p, "x", 1);
    ASSERT_EQ(turnFaceUp(p, elf, true), Response::RespOk);
    EXPECT_FALSE(elf->getFaceDown());
    EXPECT_EQ(pool(p, "x"), 0);

    MORPH_ONTO_TABLE(bear, "Test Bear", p);
    bear->setCloaked(true);
    setPool(p, "g", 1);
    setPool(p, "x", 1);
    ASSERT_EQ(turnFaceUp(p, bear, true), Response::RespOk);
    EXPECT_FALSE(bear->getFaceDown());
    EXPECT_EQ(pool(p, "x"), 0);
}

// "This doesn't affect the cost to cast creature spells face down", and a face-down source has no abilities, so it
// doesn't raise its own morph cost either.
TEST_F(MorphTest, RaisedMorphCostLeavesFaceDownSpellsAndFaceDownSourcesAlone)
{
    startGame();
    Server_Player *p = players[0];
    MORPH_ONTO_TABLE(tax, "Test Morph Tax", p);
    setPool(p, "x", 1);
    ASSERT_EQ(turnFaceUp(p, tax, true), Response::RespOk);
    EXPECT_FALSE(tax->getFaceDown());
    EXPECT_EQ(pool(p, "x"), 0);

    Server_Card *beast = put(p, "Test Mega Morph", ZoneNames::HAND);
    ASSERT_NE(beast, nullptr);
    ASSERT_EQ(moveByCommand(p, beast, ZoneNames::HAND, ZoneNames::STACK, true), Response::RespOk);
    setPool(p, "x", 4);
    GameEventStorage ges;
    EXPECT_EQ(pay(p, beast, ges).code, Response::RespOk);
    EXPECT_EQ(pool(p, "x"), 1);
}

// A grant the server can't decide puts a turn-up in doubt only when what it grants prices the turn-up.
TEST_F(MorphTest, OnlyAnUncertainMorphPriceLeavesTheTurnUpToThePlayer)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Unscripted"), nullptr);
    Server_Card *spellLender = put(p, "Test Spell Lender");
    ASSERT_NE(spellLender, nullptr);
    CAST(bear, "Test Bear", p);
    GameEventStorage ges;
    ASSERT_TRUE(pay(p, bear, ges, Pay{.preview = true}).hasIssueContaining("may be changed"))
        << "the setup: the spell price really is in doubt";
    MORPH_ONTO_TABLE(beast, "Test Mega Morph", p);
    setPool(p, "g", 1);
    setPool(p, "x", 1);
    ASSERT_EQ(turnFaceUp(p, beast, true), Response::RespOk);
    EXPECT_EQ(pool(p, "x"), 0);
    GameEventStorage undo;
    ASSERT_EQ(undoMana(p, undo), Response::RespOk);

    move(p, spellLender, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_NE(put(p, "Test Morph Lender"), nullptr);
    setPool(p, "x", 5);
    QStringList refused;
    EXPECT_NE(turnFaceUp(p, beast, true, &refused), Response::RespOk);
    EXPECT_TRUE(refused.join('\n').contains("may be changed")) << refused.join('\n').toStdString();
    EXPECT_TRUE(beast->getFaceDown());
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(pool(p, "x"), 5);
}
