/** @file manifest_test.cpp
 *  @brief Tests for Manifest, ManifestDread and Incubate: support checks, face-down entry, the dread pick, the
 *         Incubator token, and undo. Scripts are made-up cards.
 *  @ingroup Tests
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

#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// The global `RNG_Abstract *rng = nullptr;` is defined by the shared test helpers.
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
    {"manifest", "Name:Test Manifester\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Manifest | Amount$ 2\n"},
    {"manifestx", "Name:Test Manifest X\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Manifest | Amount$ X\nSVar:X:Number$3\n"},
    {"manifestzero",
     "Name:Test Manifest Zero\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Manifest | Amount$ X\nSVar:X:Number$2/Minus.2\n"},
    {"incubatex", "Name:Test Incubate X\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Incubate | Amount$ X\nSVar:X:Number$4\n"},
    {"incubatezero",
     "Name:Test Incubate Zero\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Incubate | Amount$ X\nSVar:X:Number$2/Minus.2\n"},
    {"dread", "Name:Test Dread\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ManifestDread\n"},
    {"dreadtwo", "Name:Test Dread Two\nManaCost:2 U\nTypes:Sorcery\nA:SP$ ManifestDread | Amount$ 2\n"},
    {"incubate", "Name:Test Incubate\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Incubate | Amount$ 3\n"},
    // Its front face would draw a card on entering: a face-down entry must not trigger it.
    {"herald",
     "Name:Test Herald\nManaCost:1 G\nTypes:Creature Elf\nPT:3/3\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw | "
     "TriggerDescription$ When CARDNAME enters, draw a card.\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"exilemanifest",
     "Name:Test Exile Manifest\nManaCost:2 W\nTypes:Instant\n"
     "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | SubAbility$ DBMan\n"
     "SVar:DBMan:DB$ Manifest | DefinedPlayer$ TargetedController\n"},
    {"exiledread",
     "Name:Test Exile Dread\nManaCost:2 U\nTypes:Instant\n"
     "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | SubAbility$ DBDread\n"
     "SVar:DBDread:DB$ ManifestDread | DefinedPlayer$ TargetedController\n"},
    {"playertgt", "Name:Test Player Tgt Manifest\nManaCost:2 U\nTypes:Sorcery\n"
                  "A:SP$ Pump | ValidTgts$ Player | SubAbility$ DBMan\n"
                  "SVar:DBMan:DB$ Manifest | DefinedPlayer$ TargetedController\n"},
    // Exiles three cards face down, remembers them, then manifests two of them (the Remembered set).
    {"exilemanifested", "Name:Test Exile Manifested\nManaCost:2 U\nTypes:Sorcery\n"
                        "A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | ExileFaceDown$ True | "
                        "RememberChanged$ True | SubAbility$ DBMan\n"
                        "SVar:DBMan:DB$ Manifest | Defined$ Remembered | Amount$ 2\n"},
    // KW-CLOAK: a face-down 2/2 with ward {2} that a creature card can be turned face up from for its mana cost.
    {"cloak", "Name:Test Cloaker\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Cloak | Amount$ 1\n"},
    {"cloaktop", "Name:Test Cloak Top\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Cloak | Defined$ TopOfLibrary\n"},
    {"cloakremember",
     "Name:Test Cloak Remember\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ Cloak | RememberCloaked$ True | SubAbility$ DBTap\nSVar:DBTap:DB$ Tap | Defined$ Remembered\n"},
    {"cloakremembered", "Name:Test Cloak Remembered\nManaCost:2 U\nTypes:Sorcery\n"
                        "A:SP$ Dig | DigNum$ 3 | ChangeNum$ All | DestinationZone$ Exile | ExileFaceDown$ True | "
                        "RememberChanged$ True | SubAbility$ DBCloak\n"
                        "SVar:DBCloak:DB$ Cloak | Defined$ Remembered | Amount$ 2\n"},
    // CHOICE-ZONE: Scroll of Fate's pick from the caster's own hand.
    {"manifesthand", "Name:Test Manifest Hand\nManaCost:2 U\nTypes:Sorcery\n"
                     "A:SP$ Manifest | Choices$ Card.YouCtrl | ChoiceZone$ Hand\n"},
    // The pick is a Remembered producer: a later link reads the picked cards.
    {"manifesthandremember",
     "Name:Test Manifest Hand Remember\nManaCost:2 U\nTypes:Sorcery\n"
     "A:SP$ Manifest | Choices$ Card.YouCtrl | ChoiceZone$ Hand | RememberManifested$ True | SubAbility$ DBPut\n"
     "SVar:DBPut:DB$ PutCounter | Defined$ Remembered | CounterType$ P1P1 | CounterNum$ 1\n"},
    // Cloak's hand pick (Vannifar): `Choices$` alone names the hand.
    {"cloakhand", "Name:Test Cloak Hand\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Cloak | Choices$ Card.YouCtrl\n"},
    // A hand pick for anyone but the caster stays refused.
    {"manifesthandother", "Name:Test Manifest Hand Other\nManaCost:2 U\nTypes:Sorcery\n"
                          "A:SP$ Manifest | Choices$ Card.YouCtrl | ChoiceZone$ Hand | DefinedPlayer$ Opponent\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Manifester", "main");
    deck.addCard("Test Dread", "main");
    deck.addCard("Test Dread Two", "main");
    deck.addCard("Test Incubate", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Herald", "main");
    }
    deck.addCard("Test Manifest X", "main");
    deck.addCard("Test Manifest Zero", "main");
    deck.addCard("Test Incubate X", "main");
    deck.addCard("Test Incubate Zero", "main");
    deck.addCard("Test Exile Manifest", "main");
    deck.addCard("Test Exile Manifest", "main");
    deck.addCard("Test Exile Dread", "main");
    deck.addCard("Test Player Tgt Manifest", "main");
    deck.addCard("Test Exile Manifested", "main");
    deck.addCard("Test Cloaker", "main");
    deck.addCard("Test Cloak Top", "main");
    deck.addCard("Test Cloak Remember", "main");
    deck.addCard("Test Cloak Remembered", "main");
    deck.addCard("Test Manifest Hand", "main");
    deck.addCard("Test Manifest Hand Remember", "main");
    deck.addCard("Test Manifest Hand Other", "main");
    deck.addCard("Test Cloak Hand", "main");
    return deck.writeToString_Native().toStdString();
}

class ManifestTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("incubator_c_0_0_a_phyrexian", R"(Name:Incubator Token
ManaCost:no cost
Types:Artifact Incubator
A:AB$ SetState | Cost$ 2 | Mode$ Transform | SpellDescription$ Transform this token.
AlternateMode:DoubleFaced
Oracle:

ALTERNATE

Name:Phyrexian Token
ManaCost:no cost
Types:Artifact Creature Phyrexian
PT:0/0
Oracle:
)");
        for (int i = 0; i < 3; ++i) {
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

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = to->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static void counters(Server_Card *card, const QString &type, int value)
    {
        EXPECT_TRUE(card->setCounterByType(type, value));
    }

    static Server_Counter *makeCounter(Server_Player *player, const char *name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
        return player->getCounters().last();
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static void
    pointArrow(Server_Player *caster, Server_Card *spell, Server_Player *targetPlayer, Server_Card *targetCard)
    {
        Command_CreateArrow arrow;
        arrow.set_start_player_id(caster->getPlayerId());
        arrow.set_start_zone(ZoneNames::STACK);
        arrow.set_start_card_id(spell->getId());
        arrow.set_target_player_id(targetPlayer->getPlayerId());
        if (targetCard) {
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(targetCard->getId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

int plus(Server_Card *c)
{
    return c->getCounter(c->counterIdForType("+1/+1"));
}

QList<Server_Card *> faceDownOf(Server_Player *p)
{
    QList<Server_Card *> out;
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (c->getFaceDown()) {
            out.append(c);
        }
    }
    return out;
}

QStringList topNames(Server_Player *p, int n)
{
    QStringList names;
    for (Server_Card *c : p->getZones().value(ZoneNames::DECK)->getCards().mid(0, n)) {
        names.append(c->getName());
    }
    return names;
}

int sizeOf(Server_Player *p, const char *zone)
{
    return p->getZones().value(zone)->getCards().size();
}

TEST_F(ManifestTest, SupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Manifest")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Manifest | Amount$ 2")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ManifestDread")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Incubate | Amount$ 2")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Manifest | Amount$ X")).isEmpty());
    // Defined$ Remembered is read by the chain check (an earlier link must have remembered), not by a lone link.
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ Manifest | Defined$ Remembered")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Manifest | Defined$ Self")).isEmpty());
    // #2236 made Shuffle$ True on a remembered pile a no-op (supported); shuffling the library after taking its top
    // card still stays manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Manifest | Defined$ Remembered | Shuffle$ True")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Manifest | Shuffle$ True")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ManifestDread | RememberManifested$ True")), QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ ManifestDread | DefinedPlayer$ TargetedController")).isEmpty());
    // #2148 made Incubate Times$ N supported (one Incubator per repeat); a negative repeat count stays manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Incubate | Amount$ 2 | Times$ 2")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Incubate | Amount$ 2 | Times$ -1")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Manifest")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("ManifestDread")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Incubate")), nullptr);
}

TEST_F(ManifestTest, ManifestPutsTopCardsFaceDownWithoutTriggersAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Manifester", ZoneNames::STACK);
    const QStringList before = topNames(players[0], 2);
    const int library = sizeOf(players[0], ZoneNames::DECK);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 2);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library - 2);
    // The front faces' "when this enters, draw" never sees a face-down permanent enter.
    EXPECT_EQ(sizeOf(players[0], ZoneNames::STACK), 0);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library);
    EXPECT_EQ(topNames(players[0], 2), before);
}

TEST_F(ManifestTest, DreadManifestsThePickAndBinsTheOtherAndUndoes)
{
    startGame();
    // Make the top two cards tell apart: the Incubate spell on top, a Herald under it (both placed, so the
    // shuffled deck order plays no part).
    Server_Card *spell = put(players[0], "Test Dread", ZoneNames::STACK);
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_Card *incubate = put(players[0], "Test Incubate", ZoneNames::HAND);
    Server_Card *herald = put(players[0], "Test Herald", ZoneNames::HAND);
    for (Server_Card *card : {herald, incubate}) { // Incubate last: it ends on top
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage g;
        ASSERT_EQ(players[0]->moveCard(g, players[0]->getZones().value(ZoneNames::HAND), {&move}, deck, 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(topNames(players[0], 2), (QStringList{"Test Incubate", "Test Herald"}));
    const int library = sizeOf(players[0], ZoneNames::DECK);
    const int grave = sizeOf(players[0], ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), 2);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // the others never see the two cards
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {1}, done), Response::RespOk); // manifest the Herald
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 1);
    EXPECT_EQ(down[0]->getName(), QStringLiteral("Test Herald"));
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library - 2);
    Server_CardZone *graveZone = players[0]->getZones().value(ZoneNames::GRAVE);
    EXPECT_EQ(graveZone->getCards().size(), grave + 2); // the other card and the spell
    bool binned = false;
    for (Server_Card *c : graveZone->getCards()) {
        binned |= c->getName() == QLatin1String("Test Incubate");
    }
    EXPECT_TRUE(binned);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::STACK), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(topNames(players[0], 2), (QStringList{"Test Incubate", "Test Herald"}));
    EXPECT_EQ(sizeOf(players[0], ZoneNames::GRAVE), grave);
}

TEST_F(ManifestTest, UndoOfManifestDreadDoesNotReuseTheReturnedCardsId)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dread", ZoneNames::STACK);
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_Card *incubate = put(players[0], "Test Incubate", ZoneNames::HAND);
    Server_Card *herald = put(players[0], "Test Herald", ZoneNames::HAND);
    for (Server_Card *card : {herald, incubate}) {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage g;
        ASSERT_EQ(players[0]->moveCard(g, players[0]->getZones().value(ZoneNames::HAND), {&move}, deck, 0, 0),
                  Response::RespOk);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), 2);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {1}, done), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 1);
    Server_Card *manifested = down[0];
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(manifested->getZone(), deck);
    Command_CreateToken create;
    create.set_zone(ZoneNames::TABLE);
    create.set_card_name("Test Token");
    create.set_pt("1/1");
    create.set_destroy_on_zone_change(true);
    create.set_x(0);
    create.set_y(0);
    ResponseContainer rc(0);
    GameEventStorage tokenGes;
    ASSERT_EQ(players[0]->cmdCreateToken(create, rc, tokenGes), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Token")) {
            token = card;
        }
    }
    ASSERT_NE(token, nullptr);
    EXPECT_NE(token->getId(), manifested->getId());
    QSet<int> ids;
    for (const Server_CardZone *zone : players[0]->getZones()) {
        for (const Server_Card *card : zone->getCards()) {
            EXPECT_FALSE(ids.contains(card->getId()))
                << card->getName().toStdString() << " reuses id " << card->getId();
            ids.insert(card->getId());
        }
    }
}

// Amount$ repeats manifest dread: each repetition looks at the next two cards.
TEST_F(ManifestTest, DreadTwiceLooksAtTheNextCardsAndBinsTheRestAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Dread Two", ZoneNames::STACK);
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    // Four distinguishable cards on top; each moved to the top, so the last one put is on top.
    for (const char *name : {"Test Incubate", "Test Manifest X", "Test Herald", "Test Manifest Zero"}) {
        Server_Card *card = put(players[0], name, ZoneNames::HAND);
        ASSERT_NE(card, nullptr);
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage g;
        ASSERT_EQ(players[0]->moveCard(g, players[0]->getZones().value(ZoneNames::HAND), {&move}, deck, 0, 0),
                  Response::RespOk);
    }
    ASSERT_EQ(topNames(players[0], 4),
              (QStringList{"Test Manifest Zero", "Test Herald", "Test Manifest X", "Test Incubate"}));
    const int library = sizeOf(players[0], ZoneNames::DECK);
    const int grave = sizeOf(players[0], ZoneNames::GRAVE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_EQ(first.prompt().options_size(), 2);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], first.prompt().prompt_id(), {0}, second), Response::RespOk); // manifest the top
    const Event_PromptRequest ask2 = requestOf(second);
    ASSERT_EQ(ask2.prompt().options_size(), 2) << "the second dread asks about the next two cards";
    EXPECT_EQ(ask2.prompt().options(0).label(), "Test Manifest X");
    EXPECT_EQ(ask2.prompt().options(1).label(), "Test Incubate");
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask2.prompt().prompt_id(), {0}, done), Response::RespOk);

    EXPECT_EQ(faceDownOf(players[0]).size(), 2);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library - 4);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::GRAVE), grave + 3); // two binned and the spell
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(topNames(players[0], 4),
              (QStringList{"Test Manifest Zero", "Test Herald", "Test Manifest X", "Test Incubate"}));
    EXPECT_EQ(sizeOf(players[0], ZoneNames::GRAVE), grave);
}

TEST_F(ManifestTest, IncubateMakesAnIncubatorWithCountersAndUndoes)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Incubate", ZoneNames::STACK), ges), Response::RespOk);
    QList<Server_Card *> made;
    for (Server_Card *c : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (!c->getTokenScript().isEmpty()) {
            made.append(c);
        }
    }
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(made[0]->getTokenScript(), QStringLiteral("incubator_c_0_0_a_phyrexian"));
    EXPECT_EQ(made[0]->getName(), QStringLiteral("Incubator Token"));
    EXPECT_EQ(plus(made[0]), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::TABLE), 0);
}

TEST_F(ManifestTest, TargetedControllerManifestsForTargetsControllerAndUndoes)
{
    startGame();
    Server_Card *target = put(players[1], "Test Herald", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Exile Manifest", ZoneNames::STACK);
    pointArrow(players[0], spell, players[1], target);
    const int p0DeckBefore = sizeOf(players[0], ZoneNames::DECK);
    const int p1DeckBefore = sizeOf(players[1], ZoneNames::DECK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    ASSERT_EQ(faceDownOf(players[1]).size(), 1);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), p0DeckBefore);
    EXPECT_EQ(sizeOf(players[1], ZoneNames::DECK), p1DeckBefore - 1);
    EXPECT_EQ(sizeOf(players[1], ZoneNames::EXILE), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[1]).isEmpty());
    EXPECT_EQ(sizeOf(players[1], ZoneNames::DECK), p1DeckBefore);
    EXPECT_EQ(sizeOf(players[1], ZoneNames::EXILE), 0);
}

TEST_F(ManifestTest, TargetedControllerManifestDreadAsksControllerAndHidesFromCaster)
{
    startGame();
    Server_Card *target = put(players[1], "Test Herald", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Exile Dread", ZoneNames::STACK);
    pointArrow(players[0], spell, players[1], target);
    const int p1DeckBefore = sizeOf(players[1], ZoneNames::DECK);
    const int p1GraveBefore = sizeOf(players[1], ZoneNames::GRAVE);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId());
    const Event_PromptRequest req = requestOf(ges, false);
    ASSERT_EQ(req.prompt().options_size(), 2);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // caster does not see opponent's library cards

    // Caster cannot answer an opponent's prompt.
    GameEventStorage wrong;
    EXPECT_NE(answer(players[0], req.prompt().prompt_id(), {0}, wrong), Response::RespOk);

    GameEventStorage done;
    ASSERT_EQ(answer(players[1], req.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(faceDownOf(players[1]).size(), 1);
    EXPECT_EQ(sizeOf(players[1], ZoneNames::DECK), p1DeckBefore - 2);
    EXPECT_EQ(sizeOf(players[1], ZoneNames::GRAVE), p1GraveBefore + 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[1]).isEmpty());
    EXPECT_EQ(sizeOf(players[1], ZoneNames::DECK), p1DeckBefore);
    EXPECT_EQ(sizeOf(players[1], ZoneNames::GRAVE), p1GraveBefore);
}

TEST_F(ManifestTest, TargetedControllerEdgeCasesRefuseOrNoOpCleanly)
{
    startGame();
    // Multi-target refuses cleanly.
    Server_Card *t1 = put(players[1], "Test Herald", ZoneNames::TABLE);
    Server_Card *t2 = put(players[1], "Test Herald", ZoneNames::TABLE);
    Server_Card *spellMulti = put(players[0], "Test Exile Manifest", ZoneNames::STACK);
    pointArrow(players[0], spellMulti, players[1], t1);
    pointArrow(players[0], spellMulti, players[1], t2);
    {
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spellMulti, ges), Response::RespOk);
        EXPECT_TRUE(faceDownOf(players[1]).isEmpty());
        EXPECT_EQ(sizeOf(players[1], ZoneNames::EXILE), 0);
    }

    // Player target refuses cleanly (no single permanent target -> no TargetedController).
    Server_Card *spellPlayer = put(players[0], "Test Player Tgt Manifest", ZoneNames::STACK);
    pointArrow(players[0], spellPlayer, players[1], nullptr);
    {
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spellPlayer, ges), Response::RespOk);
        EXPECT_TRUE(faceDownOf(players[1]).isEmpty());
    }

    // Empty library for TargetedController is a clean no-op after moving target to exile.
    Server_CardZone *p2Deck = players[2]->getZones().value(ZoneNames::DECK);
    Server_Card *p2Target = put(players[2], "Test Herald", ZoneNames::TABLE);
    while (!p2Deck->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage g;
        ASSERT_EQ(players[2]->moveCard(g, p2Deck, {&move}, players[2]->getZones().value(ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    Server_Card *spellEmpty = put(players[0], "Test Exile Manifest", ZoneNames::STACK);
    pointArrow(players[0], spellEmpty, players[2], p2Target);
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spellEmpty, ges), Response::RespOk);
        EXPECT_EQ(sizeOf(players[2], ZoneNames::EXILE), 1);
        EXPECT_TRUE(faceDownOf(players[2]).isEmpty());
    }
}

} // namespace

TEST_F(ManifestTest, ManifestWithAComputedAmountManifestsThatManyAndZeroDoesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Manifest X", ZoneNames::STACK);
    Server_Card *none = put(players[0], "Test Manifest Zero", ZoneNames::STACK);
    const int library = sizeOf(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(faceDownOf(players[0]).size(), 3);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library - 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    GameEventStorage zero;
    // A computed 0 manifests nothing and the spell still resolves.
    EXPECT_EQ(resolve(players[0], none, zero), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library);
}

TEST_F(ManifestTest, IncubateWithAComputedAmountGetsThatManyCountersAndZeroMakesItWithoutCounters)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Incubate X", ZoneNames::STACK), ges), Response::RespOk);
    QList<Server_Card *> made;
    for (Server_Card *c : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (!c->getTokenScript().isEmpty()) {
            made.append(c);
        }
    }
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(plus(made[0]), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    GameEventStorage zero;
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Incubate Zero", ZoneNames::STACK), zero), Response::RespOk);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::TABLE), 1);
}

TEST_F(ManifestTest, ManifestRememberedCardsFromExileHonoursAmountAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Exile Manifested", ZoneNames::STACK);
    const int library = sizeOf(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // Three cards were exiled face down and remembered; Amount$ 2 manifests two of them.
    EXPECT_EQ(faceDownOf(players[0]).size(), 2);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library - 3);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::EXILE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::EXILE), 0);
}

// ---- KW-CLOAK: DB$ Cloak puts a card onto the battlefield face down as a 2/2 with ward {2}; a creature card can be
// turned face up for its mana cost (CR 701.58). ----

namespace
{
/// Puts @p card on top of @p player's library (position 0) so the next face-down entry takes it.
void toTopOfLibrary(Server_Player *player, Server_Card *card)
{
    Server_CardZone *hand = player->getZones().value(ZoneNames::HAND);
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    ASSERT_EQ(player->moveCard(ges, hand, {&move}, deck, 0, 0), Response::RespOk);
    ASSERT_EQ(deck->getCards().first(), card);
}

/// Sets @p player's pool counter @p name (they exist from game start).
void setPool(Server_Player *player, const QString &name, int value)
{
    for (Server_Counter *counter : player->getCounters()) {
        if (counter->getName() == name) {
            EXPECT_TRUE(counter->setCount(value) || counter->getCount() == value);
            return;
        }
    }
    ADD_FAILURE() << "no pool counter " << name.toStdString();
}

int poolOf(Server_Player *player, const QString &name)
{
    for (const Server_Counter *counter : player->getCounters()) {
        if (counter->getName() == name) {
            return counter->getCount();
        }
    }
    return -1;
}
} // namespace

TEST_F(ManifestTest, CloakSupportChecks)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Cloak")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Cloak | Amount$ 2")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Cloak | Defined$ TopOfLibrary")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Cloak | Defined$ Remembered")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Cloak | RememberCloaked$ True")), QStringList{});
    // Forms the server does not resolve stay manual with a reason.
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Cloak | Choices$ Card.OppCtrl")).isEmpty());
    // #2148 made Cloak Tapped$ True supported (the cloaked card enters tapped); a non-flag value stays manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Cloak | Tapped$ True")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Cloak | Tapped$ Maybe")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Cloak | Defined$ Self")).isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Cloak")), nullptr);
}

TEST_F(ManifestTest, CloakPutsTheTopCardFaceDownAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Cloaker", ZoneNames::STACK);
    const QStringList before = topNames(players[0], 1);
    const int library = sizeOf(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 1);
    EXPECT_TRUE(down[0]->isCloaked());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library - 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library);
    EXPECT_EQ(topNames(players[0], 1), before);
}

TEST_F(ManifestTest, CloakRemembersTheCloakedCardForALaterLink)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Cloak Remember", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 1);
    EXPECT_TRUE(down[0]->isCloaked());
    EXPECT_TRUE(down[0]->getTapped()) << "the later link acted on the remembered cloaked card";
}

TEST_F(ManifestTest, CloakRememberedCardsFromExileHonoursAmountAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Cloak Remembered", ZoneNames::STACK);
    const int library = sizeOf(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 2);
    for (Server_Card *card : down) {
        EXPECT_TRUE(card->isCloaked());
    }
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library - 3);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::EXILE), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::EXILE), 0);
}

TEST_F(ManifestTest, CloakedCreatureTurnsFaceUpForItsManaCost)
{
    startGame();
    // The top card is a Herald (a 3/3 creature for {1}{G}): a cloaked creature card may be turned face up for its
    // mana cost.
    toTopOfLibrary(players[0], put(players[0], "Test Herald", ZoneNames::HAND));
    Server_Card *spell = put(players[0], "Test Cloaker", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 1);
    Server_Card *card = down[0];
    ASSERT_EQ(card->getName(), QStringLiteral("Test Herald"));
    ASSERT_TRUE(card->isCloaked());
    setPool(players[0], QStringLiteral("g"), 1);
    setPool(players[0], QStringLiteral("x"), 1);

    Command_FlipCard cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(card->getId());
    cmd.set_face_down(false);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage flipGes;
    ASSERT_EQ(players[0]->cmdFlipCard(cmd, rc, flipGes), Response::RespOk);
    EXPECT_FALSE(card->getFaceDown());
    EXPECT_EQ(poolOf(players[0], QStringLiteral("g")), 0);
    EXPECT_EQ(poolOf(players[0], QStringLiteral("x")), 0);
}

TEST_F(ManifestTest, CloakedNonCreatureCannotBeTurnedFaceUp)
{
    startGame();
    toTopOfLibrary(players[0], put(players[0], "Test Cloak Top", ZoneNames::HAND));
    Server_Card *spell = put(players[0], "Test Cloaker", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 1);
    Server_Card *card = down[0];
    ASSERT_EQ(card->getName(), QStringLiteral("Test Cloak Top"));
    setPool(players[0], QStringLiteral("u"), 1);
    setPool(players[0], QStringLiteral("x"), 2);

    Command_FlipCard cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(card->getId());
    cmd.set_face_down(false);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    GameEventStorage flipGes;
    EXPECT_NE(players[0]->cmdFlipCard(cmd, rc, flipGes), Response::RespOk);
    EXPECT_TRUE(card->getFaceDown()) << "a sorcery can only be turned up by hand";
    EXPECT_EQ(poolOf(players[0], QStringLiteral("u")), 1) << "nothing is paid";
}

// #4124: everyone is sent the row, so it must not tell what kind of card lies there.
TEST_F(ManifestTest, AFaceDownNonCreatureGoesToTheCreatureRow)
{
    startGame();
    toTopOfLibrary(players[0], put(players[0], "Test Cloak Top", ZoneNames::HAND));
    Server_Card *spell = put(players[0], "Test Cloaker", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 1);
    ASSERT_EQ(down[0]->getName(), QStringLiteral("Test Cloak Top"));
    EXPECT_EQ(down[0]->getY(), 0);
}

// CHOICE-ZONE: Scroll of Fate's `Choices$ Card.YouCtrl | ChoiceZone$ Hand` asks only the caster, manifests the
// picked hand card face down and undoes as one unit.
TEST_F(ManifestTest, ManifestFromHandChoicesAsksTheCasterAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Manifest Hand", ZoneNames::STACK);
    put(players[0], "Test Herald", ZoneNames::HAND);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    const int library = sizeOf(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), hand);
    const QList<Server_Card *> handCards = players[0]->getZones().value(ZoneNames::HAND)->getCards();
    for (int i = 0; i < handCards.size(); ++i) {
        EXPECT_EQ(req.prompt().options(i).card_id(), handCards[i]->getId())
            << "a hand option names the card by id, not by its position in hand";
    }
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // the hand is shown to its owner only
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(faceDownOf(players[0]).size(), 1);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand - 1);
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
}

// CLOAK-CHOICES: `Cloak | Choices$ Card.YouCtrl` asks the caster, cloaks the picked hand card and undoes as one unit.
TEST_F(ManifestTest, CloakFromHandChoicesCloaksThePickAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Cloak Hand", ZoneNames::STACK);
    put(players[0], "Test Herald", ZoneNames::HAND);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), hand);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {0}, done), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 1);
    EXPECT_TRUE(down[0]->isCloaked());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand - 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
}

// CHOICE-ZONE: the hand pick is a Remembered producer, so a later link reads the picked card (the produced flag is
// set like the library path's) and the whole resolve undoes as one unit.
TEST_F(ManifestTest, ManifestFromHandChoicesFeedsALaterRememberedLinkAndUndoes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Manifest Hand Remember", ZoneNames::STACK);
    put(players[0], "Test Herald", ZoneNames::HAND);
    const int hand = sizeOf(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest req = requestOf(ges);
    ASSERT_EQ(req.prompt().options_size(), hand);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], req.prompt().prompt_id(), {0}, done), Response::RespOk);
    const QList<Server_Card *> down = faceDownOf(players[0]);
    ASSERT_EQ(down.size(), 1);
    EXPECT_EQ(plus(down[0]), 1) << "the later link read the picked card";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::HAND), hand);
}

// A hand pick the server doesn't read is refused: nothing is asked and no library card is manifested instead.
TEST_F(ManifestTest, ManifestFromAnotherPlayersHandIsRefused)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Manifest Hand Other", ZoneNames::STACK);
    const int library = sizeOf(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_TRUE(faceDownOf(players[0]).isEmpty());
    EXPECT_EQ(sizeOf(players[0], ZoneNames::DECK), library);
}
