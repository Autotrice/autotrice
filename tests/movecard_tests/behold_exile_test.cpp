/** @file behold_exile_test.cpp
 *  @brief BEHOLD-EXILE: `Mode$ RaiseCost | Cost$ BeholdExile<N/valid>` on a spell; CostPayer asks which matching
 * permanent or hand card to behold, exiles it with the payment, and undo puts it back.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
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
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"champion",
     "Name:Test Champion\nManaCost:G\nTypes:Creature Elf\nPT:3/3\nS:Mode$ RaiseCost | ValidCard$ Card.Self | "
     "Activator$ You | Type$ Spell | Cost$ BeholdExile<1/Elf> | EffectZone$ All | Description$ x\n"},
    {"keeper",
     "Name:Test Keeper\nManaCost:G\nTypes:Creature Elf\nPT:3/3\nS:Mode$ RaiseCost | ValidCard$ Card.Self | "
     "Activator$ You | Type$ Spell | Cost$ BeholdExile<1/Elf> | EffectZone$ All | Description$ x\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn | "
     "TriggerDescription$ When this leaves the battlefield, return the exiled card to its owner's hand.\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Hand\n"},
    {"goblin", "Name:Test Goblin\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"},
    // The real Forge script of Champion of the Weird.
    {"champion_of_the_weird",
     "Name:Champion of the Weird\n"
     "ManaCost:3 B\n"
     "Types:Creature Goblin Berserker\n"
     "PT:5/5\n"
     "S:Mode$ RaiseCost | ValidCard$ Card.Self | Activator$ You | Type$ Spell | Cost$ BeholdExile<1/Goblin> | "
     "EffectZone$ All | Description$ As an additional cost to cast this spell, behold a Goblin and exile it. (Exile a "
     "Goblin you control or a Goblin card from your hand.)\n"
     "A:AB$ Blight | Cost$ PayLife<1> Blight<2> | SorcerySpeed$ True | ValidTgts$ Opponent | Num$ 2 | "
     "SpellDescription$ Target opponent blights 2. Activate only as a sorcery.\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigChangeZone | "
     "TriggerDescription$ When this creature leaves the battlefield, return the exiled card to its owner's hand.\n"
     "SVar:TrigChangeZone:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Hand\n"
     "SVar:PlayMain1:TRUE\n"
     "DeckHints:Type$Goblin\n"},
    // An exile cost CostPayer cannot pick (an X amount): paid by hand, so the server does not know what was exiled.
    {"hand_keeper",
     "Name:Test Hand Keeper\nManaCost:G\nTypes:Creature Elf\nPT:2/2\n"
     "A:SP$ PermanentCreature | Cost$ G Exile<X/Creature>\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZoneAll | ChangeType$ Card.ExiledWithSource | Origin$ Exile | Destination$ Hand\n"},
    // A delve another permanent grants: not the spell's own cost.
    {"delver",
     "Name:Test Delver\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Hand\n"},
    {"delve_granter", "Name:Test Delve Granter\nManaCost:G\nTypes:Enchantment\n"
                      "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Delve\n"},
    {"instant", "Name:Test Instant\nManaCost:U\nTypes:Instant\n"},
    {"sorcery", "Name:Test Sorcery\nManaCost:U\nTypes:Sorcery\n"},
    // The real Forge scripts of Fear of Abduction and Murktide Regent.
    {"fear_of_abduction",
     "Name:Fear of Abduction\n"
     "ManaCost:4 W W\n"
     "Types:Enchantment Creature Nightmare\n"
     "PT:5/5\n"
     "A:SP$ PermanentCreature | Cost$ 4 W W Exile<1/Creature>\n"
     "K:Flying\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile | "
     "TriggerDescription$ When CARDNAME enters, exile target creature an opponent controls.\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl | "
     "TgtPrompt$ Select target creature an opponent controls.\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn | "
     "TriggerDescription$ When CARDNAME leaves the battlefield, put each card exiled with it into its owner's hand.\n"
     "SVar:TrigReturn:DB$ ChangeZoneAll | ChangeType$ Card.ExiledWithSource | Origin$ Exile | Destination$ Hand\n"},
    {"murktide_regent",
     "Name:Murktide Regent\n"
     "ManaCost:5 U U\n"
     "Types:Creature Dragon\n"
     "PT:3/3\n"
     "K:Delve\n"
     "K:Flying\n"
     "K:etbCounter:P1P1:X:no Condition:CARDNAME enters with a +1/+1 counter on it for each instant and sorcery card "
     "exiled with it.\n"
     "SVar:X:Count$ValidExile Instant.ExiledWithSource,Sorcery.ExiledWithSource\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Elf", "main");
    deck.addCard("Test Elf", "main");
    deck.addCard("Test Champion", "main");
    deck.addCard("Test Keeper", "main");
    deck.addCard("Test Goblin", "main");
    deck.addCard("Champion of the Weird", "main");
    deck.addCard("Fear of Abduction", "main");
    deck.addCard("Test Hand Keeper", "main");
    deck.addCard("Test Delver", "main");
    deck.addCard("Test Delve Granter", "main");
    deck.addCard("Murktide Regent", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Instant", "main");
        deck.addCard("Test Sorcery", "main");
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
    QList<int> picks;            ///< graveyard cards to delve
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class BeholdExileTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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
        for (const int id : p.picks) {
            auto *pick = cmd.add_sources();
            pick->set_card_id(id);
            pick->set_ability_index(CostPayRequest::kConvokeAbilityIndex);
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

/// Casts the champion for G with only the listed elves available to behold.
#define SETUP(p)                                                                                                       \
    startGame();                                                                                                       \
    Server_Player *p = players[0];                                                                                     \
    emptyHandOf(p, "Test Elf");                                                                                        \
    emptyHandOf(p, "Test Champion");                                                                                   \
    emptyHandOf(p, "Test Keeper");                                                                                     \
    emptyHandOf(p, "Test Goblin");                                                                                     \
    emptyHandOf(p, "Champion of the Weird");                                                                           \
    setPool(p, "g", 1)

TEST_F(BeholdExileTest, AHandCardIsAskedForExiledAndUndone)
{
    SETUP(p);
    Server_Card *elf = put(p, "Test Elf", ZoneNames::HAND);
    Server_Card *spell = put(p, "Test Champion", ZoneNames::STACK);
    ASSERT_TRUE(elf && spell);
    const int hand = handSize(p);
    GameEventStorage ges;
    const Paid asked = pay(p, spell, ges);
    EXPECT_FALSE(asked.response.paid()) << asked.response.DebugString();
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 1);
    EXPECT_EQ(prompt->spec.options.first().cardId, elf->getId());
    EXPECT_EQ(pool(p, "g"), 1) << "nothing is paid before the answer";
    answer(p, 0);
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(handSize(p), hand - 1);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_EQ(handSize(p), hand);
    EXPECT_TRUE(zone(p, ZoneNames::EXILE)->getCards().isEmpty());
}

TEST_F(BeholdExileTest, APermanentCanBeBeheldExiledAndUndone)
{
    SETUP(p);
    Server_Card *elf = put(p, "Test Elf");
    Server_Card *spell = put(p, "Test Champion", ZoneNames::STACK);
    ASSERT_TRUE(elf && spell);
    GameEventStorage ges;
    pay(p, spell, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_TRUE(zone(p, ZoneNames::TABLE)->getCards().isEmpty());
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(zone(p, ZoneNames::EXILE)->getCards().isEmpty());
}

TEST_F(BeholdExileTest, RefusedWithNothingToBeholdAndNothingChanges)
{
    SETUP(p);
    Server_Card *spell = put(p, "Test Champion", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    const Paid refused = pay(p, spell, ges);
    EXPECT_FALSE(refused.response.paid());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(pool(p, "g"), 1);
}

/// #4594: the card a cost exiled is exiled with the spell, and the record follows it onto the battlefield, so the
/// leaves-the-battlefield trigger returns it (CR 607.2a, CR 400.7). @p undoFirst resolves, undoes the resolve and
/// resolves again before the creature leaves.
#define LEAVES_RETURNS_BEHELD(creatureName, beheldName, undoFirst)                                                     \
    do {                                                                                                               \
        SETUP(p);                                                                                                      \
        setPool(p, "b", 1);                                                                                            \
        setPool(p, "g", 3);                                                                                            \
        Server_Card *beheld = put(p, beheldName, ZoneNames::HAND);                                                     \
        Server_Card *spell = put(p, creatureName, ZoneNames::STACK);                                                   \
        ASSERT_TRUE(beheld &&spell);                                                                                   \
        GameEventStorage ges;                                                                                          \
        pay(p, spell, ges);                                                                                            \
        answer(p, 0);                                                                                                  \
        ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1);                                                    \
        ASSERT_EQ(game->getEffectStatics().size(), 1);                                                                 \
        EXPECT_TRUE(game->getEffectStatics().first().exiledWith);                                                      \
        ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);                                                           \
        if (undoFirst) {                                                                                               \
            ASSERT_EQ(undoResolve(p, ges), Response::RespOk);                                                          \
            ASSERT_EQ(game->getEffectStatics().size(), 1);                                                             \
            ASSERT_EQ(game->getEffectStatics().first().sourceZoneChanges, spell->getZoneChanges());                    \
            ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);                                                       \
        }                                                                                                              \
        ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);                                                    \
        ASSERT_EQ(game->getEffectStatics().size(), 1);                                                                 \
        EXPECT_EQ(game->getEffectStatics().first().sourceZoneChanges, spell->getZoneChanges());                        \
        GameCommand command;                                                                                           \
        auto *dies = command.MutableExtension(Command_MoveCard::ext);                                                  \
        dies->set_start_player_id(p->getPlayerId());                                                                   \
        dies->set_start_zone(ZoneNames::TABLE);                                                                        \
        dies->mutable_cards_to_move()->add_card()->set_card_id(spell->getId());                                        \
        dies->set_target_player_id(p->getPlayerId());                                                                  \
        dies->set_target_zone(ZoneNames::GRAVE);                                                                       \
        dies->set_x(0);                                                                                                \
        dies->set_y(0);                                                                                                \
        ResponseContainer rc(0);                                                                                       \
        ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);                                          \
        Server_Card *offer = nullptr;                                                                                  \
        for (Server_Card * card : zone(p, ZoneNames::STACK)->getCards()) {                                             \
            if (card->isOfferedTrigger()) {                                                                            \
                offer = card;                                                                                          \
            }                                                                                                          \
        }                                                                                                              \
        ASSERT_NE(offer, nullptr);                                                                                     \
        const int hand = handSize(p);                                                                                  \
        ASSERT_EQ(resolve(p, offer, ges), Response::RespOk);                                                           \
        EXPECT_EQ(handSize(p), hand + 1);                                                                              \
        EXPECT_TRUE(zone(p, ZoneNames::EXILE)->getCards().isEmpty());                                                  \
    } while (false)

TEST_F(BeholdExileTest, TheBeheldCardReturnsWhenTheCreatureLeaves)
{
    LEAVES_RETURNS_BEHELD("Test Keeper", "Test Elf", false);
}

TEST_F(BeholdExileTest, TheRecordSurvivesUndoAndRedoOfTheResolve)
{
    LEAVES_RETURNS_BEHELD("Test Keeper", "Test Elf", true);
}

TEST_F(BeholdExileTest, ChampionOfTheWeirdReturnsItsGoblin)
{
    LEAVES_RETURNS_BEHELD("Champion of the Weird", "Test Goblin", false);
}

TEST_F(BeholdExileTest, ChampionOfTheWeirdKeepsItsGoblinAcrossUndoAndRedo)
{
    LEAVES_RETURNS_BEHELD("Champion of the Weird", "Test Goblin", true);
}

TEST_F(BeholdExileTest, UndoOfThePaymentDropsTheExiledWithRecord)
{
    SETUP(p);
    Server_Card *elf = put(p, "Test Elf", ZoneNames::HAND);
    Server_Card *spell = put(p, "Test Keeper", ZoneNames::STACK);
    ASSERT_TRUE(elf && spell);
    GameEventStorage ges;
    pay(p, spell, ges);
    answer(p, 0);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

/// #4594, CR 607.2a: Fear of Abduction's own printed cost exiles one of its controller's creatures; with the
/// creature it exiles on entering, both return to their owners' hands when it leaves.
TEST_F(BeholdExileTest, FearOfAbductionReturnsBothExiledCreaturesWhenItLeaves)
{
    SETUP(p);
    for (const char *name : {"Fear of Abduction", "Test Instant", "Test Sorcery"}) {
        emptyHandOf(p, name);
    }
    Server_Player *opponent = players[1];
    setPool(p, "w", 2);
    setPool(p, "g", 4);
    Server_Card *ownElf = put(p, "Test Elf");
    Server_Card *theirGoblin = put(opponent, "Test Goblin");
    Server_Card *spell = put(p, "Fear of Abduction", ZoneNames::STACK);
    ASSERT_TRUE(ownElf && theirGoblin && spell);
    GameEventStorage ges;
    pay(p, spell, ges);
    if (game->getPendingResolve()) {
        answer(p, 0);
    }
    ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 1) << "the cost exiled the Elf";
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    game->offerTriggers(ges);
    const auto offerOn = [&]() -> Server_Card * {
        for (Server_Card *card : zone(p, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    };
    Server_Card *enters = offerOn();
    ASSERT_NE(enters, nullptr);
    ASSERT_EQ(arrow(p, enters, theirGoblin), Response::RespOk);
    ASSERT_EQ(resolve(p, enters, ges), Response::RespOk);
    ASSERT_EQ(zone(opponent, ZoneNames::EXILE)->getCards().size(), 1);

    GameCommand command;
    auto *dies = command.MutableExtension(Command_MoveCard::ext);
    dies->set_start_player_id(p->getPlayerId());
    dies->set_start_zone(ZoneNames::TABLE);
    dies->mutable_cards_to_move()->add_card()->set_card_id(spell->getId());
    dies->set_target_player_id(p->getPlayerId());
    dies->set_target_zone(ZoneNames::GRAVE);
    dies->set_x(0);
    dies->set_y(0);
    ResponseContainer rc(0);
    ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
    Server_Card *leaves = offerOn();
    ASSERT_NE(leaves, nullptr);
    const int ownHand = handSize(p);
    const int theirHand = handSize(opponent);
    ASSERT_EQ(resolve(p, leaves, ges), Response::RespOk);
    EXPECT_EQ(handSize(p), ownHand + 1) << "the creature the cost exiled returns";
    EXPECT_EQ(handSize(opponent), theirHand + 1) << "the creature its trigger exiled returns";
    EXPECT_TRUE(zone(p, ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(zone(opponent, ZoneNames::EXILE)->getCards().isEmpty());
}

/// A cost exile CostPayer did not record (paid by hand: an X amount it can't pick, or a spell that never went through
/// payment) leaves the exiled-with set incomplete, so the leaves trigger must refuse ("resolve it by hand") instead of
/// returning only what the ETB exiled.
#define HAND_PAID_RETURN_REFUSES(cardName)                                                                             \
    do {                                                                                                               \
        SETUP(p);                                                                                                      \
        emptyHandOf(p, cardName);                                                                                      \
        Server_Player *opponent = players[1];                                                                          \
        Server_Card *theirGoblin = put(opponent, "Test Goblin");                                                       \
        Server_Card *spell = put(p, cardName, ZoneNames::STACK);                                                       \
        ASSERT_TRUE(theirGoblin &&spell);                                                                              \
        GameEventStorage ges;                                                                                          \
        ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);                                                           \
        game->offerTriggers(ges);                                                                                      \
        const auto offerOn = [&]() -> Server_Card * {                                                                  \
            for (Server_Card * card : zone(p, ZoneNames::STACK)->getCards()) {                                         \
                if (card->isOfferedTrigger()) {                                                                        \
                    return card;                                                                                       \
                }                                                                                                      \
            }                                                                                                          \
            return nullptr;                                                                                            \
        };                                                                                                             \
        Server_Card *enters = offerOn();                                                                               \
        ASSERT_NE(enters, nullptr);                                                                                    \
        ASSERT_EQ(arrow(p, enters, theirGoblin), Response::RespOk);                                                    \
        ASSERT_EQ(resolve(p, enters, ges), Response::RespOk);                                                          \
        ASSERT_EQ(zone(opponent, ZoneNames::EXILE)->getCards().size(), 1);                                             \
        GameCommand command;                                                                                           \
        auto *dies = command.MutableExtension(Command_MoveCard::ext);                                                  \
        dies->set_start_player_id(p->getPlayerId());                                                                   \
        dies->set_start_zone(ZoneNames::TABLE);                                                                        \
        dies->mutable_cards_to_move()->add_card()->set_card_id(spell->getId());                                        \
        dies->set_target_player_id(p->getPlayerId());                                                                  \
        dies->set_target_zone(ZoneNames::GRAVE);                                                                       \
        dies->set_x(0);                                                                                                \
        dies->set_y(0);                                                                                                \
        ResponseContainer rc(0);                                                                                       \
        ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);                                          \
        Server_Card *leaves = offerOn();                                                                               \
        ASSERT_NE(leaves, nullptr);                                                                                    \
        GameEventStorage leaveGes;                                                                                     \
        EXPECT_EQ(resolve(p, leaves, leaveGes), Response::RespContextError);                                           \
        QString refusal;                                                                                               \
        for (const auto *item : leaveGes.getGameEventList()) {                                                         \
            const GameEvent &event = item->getGameEvent();                                                             \
            if (event.HasExtension(Event_GameLogNotice::ext) &&                                                        \
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {  \
                refusal = QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());               \
            }                                                                                                          \
        }                                                                                                              \
        EXPECT_TRUE(refusal.contains(QLatin1String("resolve it by hand"))) << refusal.toStdString();                   \
        EXPECT_EQ(zone(opponent, ZoneNames::EXILE)->getCards().size(), 1)                                              \
            << "nothing returned as if it were complete";                                                              \
    } while (false)

TEST_F(BeholdExileTest, AHandPaidExileCostMakesTheReturnTriggerRefuse)
{
    HAND_PAID_RETURN_REFUSES("Test Hand Keeper");
}

/// Fear of Abduction put on the stack and resolved without CostPayer (an alternative cost, an added second pick part):
/// its `Exile<1/Creature>` was paid by hand and recorded nothing, so the return must not come back partial.
TEST_F(BeholdExileTest, FearOfAbductionPaidByHandMakesTheReturnTriggerRefuse)
{
    HAND_PAID_RETURN_REFUSES("Fear of Abduction");
}

/// CR 607.2a: a Delve another permanent grants is not the spell's own cost, so what it exiles is not exiled with it.
TEST_F(BeholdExileTest, AGrantedDelveExilesNothingWithTheSpell)
{
    SETUP(p);
    for (const char *name : {"Test Delver", "Test Delve Granter"}) {
        emptyHandOf(p, name);
    }
    ASSERT_NE(put(p, "Test Delve Granter"), nullptr);
    Server_Card *first = put(p, "Test Instant", ZoneNames::GRAVE);
    Server_Card *second = put(p, "Test Sorcery", ZoneNames::GRAVE);
    Server_Card *spell = put(p, "Test Delver", ZoneNames::STACK);
    ASSERT_TRUE(first && second && spell);
    GameEventStorage ges;
    Pay payment;
    payment.hasPayment = true;
    payment.g = 1;
    payment.picks = {first->getId(), second->getId()};
    const Paid paid = pay(p, spell, ges, payment);
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 2) << "the delve was paid";
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

/// #4594, CR 607.2a: the cards Murktide Regent's own Delve exiles are exiled with it, so it enters with a counter for
/// each instant and sorcery among them (and none for the creature card).
TEST_F(BeholdExileTest, MurktideRegentCountsTheInstantsAndSorceriesItDelved)
{
    SETUP(p);
    for (const char *name : {"Murktide Regent", "Test Instant", "Test Sorcery"}) {
        emptyHandOf(p, name);
    }
    Server_Card *instant = put(p, "Test Instant", ZoneNames::GRAVE);
    Server_Card *sorcery = put(p, "Test Sorcery", ZoneNames::GRAVE);
    Server_Card *creature = put(p, "Test Elf", ZoneNames::GRAVE);
    Server_Card *spell = put(p, "Murktide Regent", ZoneNames::STACK);
    ASSERT_TRUE(instant && sorcery && creature && spell);
    setPool(p, "u", 2);
    setPool(p, "g", 2);
    GameEventStorage ges;
    Pay payment;
    payment.hasPayment = true;
    payment.u = 2;
    payment.g = 2;
    payment.picks = {instant->getId(), sorcery->getId(), creature->getId()};
    const Paid paid = pay(p, spell, ges, payment);
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 3);
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    int counters = 0;
    for (const int count : spell->getCounters()) {
        counters += count;
    }
    EXPECT_EQ(counters, 2) << "one for the instant, one for the sorcery";
}

} // namespace
