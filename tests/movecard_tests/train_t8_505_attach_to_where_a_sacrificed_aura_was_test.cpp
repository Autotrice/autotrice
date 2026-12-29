/** @file train_t8_505_attach_to_where_a_sacrificed_aura_was_test.cpp
 *  @brief T8-505: `Defined$ AttachedBy Sacrificed` reads the host a sacrificed Aura was on (the Crown cycle),
 *         including `Valid ... sharesCreatureTypeWith AttachedBy Sacrificed`, and
 *         `ChangeZone ... AttachAfter$ <selector>` asks for a host after the card pick and attaches the found
 *         card there (Quest for the Holy Relic, Stonehewer Giant). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:2\nTypes:Artifact Creature Golem\nPT:1/1\n"},
    {"legend", "Name:Test Legend\nManaCost:1 W\nTypes:Legendary Creature Human Soldier\nPT:1/1\n"},
    // The Crown cycle: sacrifice the Aura, pump its host and the creatures sharing a creature type with it.
    {"crown", "Name:Test Crown\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
              "A:AB$ Pump | Cost$ Sac<1/CARDNAME> | Defined$ AttachedBy Sacrificed & Valid "
              "Creature.sharesCreatureTypeWith AttachedBy Sacrificed | NumAtt$ +1 | NumDef$ +1\n"},
    {"awe", "Name:Test Awe\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
            "A:AB$ Pump | Cost$ Sac<1/CARDNAME> | Defined$ AttachedBy Sacrificed & Valid "
            "Creature.sharesCreatureTypeWith AttachedBy Sacrificed | KW$ Protection from black & Protection from "
            "red\n"},
    {"sword", "Name:Test Sword\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"},
    {"restricted", "Name:Test Restricted Sword\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1:Creature.Legendary\n"},
    // Blackblade Reforged: a limited equip cost and a plain one.
    {"blackblade", "Name:Test Blackblade\nManaCost:2\nTypes:Legendary Artifact Equipment\n"
                   "K:Equip:3:Creature.YouCtrl+Legendary:legendary creature\nK:Equip:7\n"},
    // Konda's Banner: a real limit on what it can be attached to.
    {"banner", "Name:Test Banner\nManaCost:2\nTypes:Legendary Artifact Equipment\nK:Equip:2\n"
               "S:Mode$ CantAttach | ValidCard$ Card.Self | Target$ Creature.nonLegendary | Description$ CARDNAME can "
               "be attached only to a legendary creature.\n"},
    {"living", "Name:Test Living Sword\nManaCost:2\nTypes:Artifact Creature Equipment\nPT:1/1\nK:Equip:1\n"},
    {"proartifact",
     "Name:Test Pro Artifact\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:Protection:Artifact:artifacts\n"},
    {"unequippable", "Name:Test Unequippable\nManaCost:1 W\nTypes:Creature Goat\nPT:2/2\n"
                     "S:Mode$ CantAttach | ValidCard$ Card.Equipment | Target$ Card.Self | Description$ CARDNAME can't "
                     "be equipped.\n"},
    // A limit with a part the server can't read.
    {"unclear", "Name:Test Unclear\nManaCost:1 W\nTypes:Creature Goat\nPT:2/2\n"
                "S:Mode$ CantAttach | ValidCard$ Card.madeUpProperty | Target$ Card.Self | Description$ Unclear.\n"},
    // Stonehewer Giant: the search is an activated ability of a creature.
    {"giant", "Name:Test Giant\nManaCost:3 W W\nTypes:Creature Giant Warrior\nPT:4/4\n"
              "A:AB$ ChangeZone | Cost$ T | Origin$ Library | Destination$ Battlefield | ChangeType$ "
              "Card.Equipment+YouOwn | ChangeNum$ 1 | AttachAfter$ Creature.YouCtrl\n"},
    // Search, then attach the found card to a chosen creature you control.
    {"quest", "Name:Test Quest\nManaCost:1 W\nTypes:Sorcery\n"
              "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ Equipment | ChangeNum$ 1 "
              "| AttachAfter$ Creature.YouCtrl\n"},
};

const char *kEquipment[] = {"Test Sword", "Test Restricted Sword", "Test Blackblade", "Test Banner",
                            "Test Living Sword"};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Golem", "Test Legend", "Test Crown", "Test Awe", "Test Quest"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (const char *name : kEquipment) {
        deck.addCard(name, "main");
    }
    for (const char *name : {"Test Pro Artifact", "Test Unequippable", "Test Unclear", "Test Giant"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// Whether the script's whole face is supported: one ability entry, and it is supported.
bool supported(const QString &script)
{
    const rules::CardScript parsed = rules::CardScript::parse(script);
    if (parsed.faces.isEmpty()) {
        return false;
    }
    const rules::FaceSupport support = rules::checkSupport(parsed.faces[0]);
    return support.abilities.size() == 1 && support.abilities[0].supported;
}

class T8505AttachTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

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

    /// Moves every copy of @p name from the hand to the library, so a search finds it.
    void allToLibrary(Server_Player *player, const QString &name)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        for (Server_Card *card : hand->getCards()) {
            if (card->getName() != name) {
                continue;
            }
            CardToMove move;
            move.set_card_id(card->getId());
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, hand, {&move}, deck, 0, 0), Response::RespOk);
        }
    }

    /// Moves every copy of @p name out of the library into the hand, so a search does not offer it.
    void noneInLibrary(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        for (bool moved = true; moved;) {
            moved = false;
            const QList<Server_Card *> cards = deck->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name) {
                    continue;
                }
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                ASSERT_EQ(player->moveCard(ges, deck, {&move}, hand, 0, 0), Response::RespOk);
                moved = true;
                break;
            }
        }
    }

    /// Leaves @p name as the only Equipment a search of the library finds.
    void onlyEquipmentInLibrary(Server_Player *player, const QString &name)
    {
        for (const char *other : kEquipment) {
            if (name != QLatin1String(other)) {
                noneInLibrary(player, other);
            }
        }
        allToLibrary(player, name);
    }

    static Server_Card *findIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        for (Server_Card *card : zone(player, zoneName)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }

    void attachTo(Server_Card *aura, Server_Card *host)
    {
        Command_AttachCard attach;
        attach.set_start_zone(ZoneNames::TABLE);
        attach.set_card_id(aura->getId());
        attach.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
        attach.set_target_zone(ZoneNames::TABLE);
        attach.set_target_card_id(host->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(aura->getZone()->getPlayer()->cmdAttachCard(attach, rc, ges), Response::RespOk);
        ASSERT_EQ(aura->getParentCard(), host);
    }

    /// Activates ability @p index of @p card, paying its cost, and returns the token it put on the stack.
    Server_Card *activate(Server_Card *card, int index = 0)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(card->getZone()->getPlayer()->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = card->getZone()->getPlayer()->getZones().value(ZoneNames::STACK)->getCards();
        return stack.isEmpty() ? nullptr : stack.last();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static Response::ResponseCode
    answer(Server_Player *player, const Event_PromptRequest &request, int option, GameEventStorage &ges)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        reply.add_option(option);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(reply, rc, ges);
    }

    /// Resolves @p search and picks the one card it offers. @p after holds what came next (a host question, a notice).
    void pickTheFoundCard(Server_Player *player,
                          Server_Card *search,
                          GameEventStorage &after,
                          Response::ResponseCode expected = Response::RespOk)
    {
        GameEventStorage picked;
        ASSERT_EQ(resolve(player, search, picked), Response::RespOk) << noticeText(picked).toStdString();
        const Event_PromptRequest cardPick = requestOf(picked);
        ASSERT_EQ(cardPick.prompt().options_size(), 1);
        ASSERT_EQ(answer(player, cardPick, 0, after), expected);
    }

    /// The option index that names @p card, or -1.
    static int optionFor(const Event_PromptRequest &request, const Server_Card *card)
    {
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            const auto &option = request.prompt().options(i);
            if (option.card_id() == card->getId() &&
                option.player_id() == card->getZone()->getPlayer()->getPlayerId()) {
                return i;
            }
        }
        return -1;
    }

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

// The Crown cycle's Defined$ value parses: AttachedBy of the sacrificed Aura, and a creature sharing a type with it.
TEST(T8505Support, SacrificedHostIsRead)
{
    EXPECT_TRUE(supported(QStringLiteral("Name:Test\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                                         "A:AB$ Pump | Cost$ Sac<1/CARDNAME> | Defined$ AttachedBy Sacrificed & Valid "
                                         "Creature.sharesCreatureTypeWith AttachedBy Sacrificed | NumAtt$ +1\n")));
    // A host no part of the server can find stays manual.
    EXPECT_FALSE(supported(QStringLiteral("Name:Test\nManaCost:W\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
                                          "A:AB$ Pump | Cost$ Sac<1/CARDNAME> | Defined$ AttachedBy Remembered | "
                                          "NumAtt$ +1\n")));
}

// AttachAfter on a library search onto the battlefield is read; a shape the server does not plan stays manual.
TEST(T8505Support, AttachAfterIsRead)
{
    EXPECT_TRUE(supported(QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Sorcery\n"
                                         "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeType$ "
                                         "Equipment | ChangeNum$ 1 | AttachAfter$ Creature.YouCtrl\n")));
    // Into the hand there is nothing to attach to.
    EXPECT_FALSE(supported(QStringLiteral("Name:Test\nManaCost:1 W\nTypes:Sorcery\n"
                                          "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ "
                                          "Equipment | ChangeNum$ 1 | AttachAfter$ Creature.YouCtrl\n")));
}

// The sacrificed Aura's host and the creatures sharing a creature type with it are pumped, nothing else.
TEST_F(T8505AttachTest, TheSacrificedAurasHostAndSharedTypesGetThePump)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *sharer = put(p, "Test Bear");
    Server_Card *other = put(p, "Test Golem");
    Server_Card *crown = put(p, "Test Crown");
    ASSERT_NE(host, nullptr);
    ASSERT_NE(sharer, nullptr);
    ASSERT_NE(other, nullptr);
    ASSERT_NE(crown, nullptr);
    attachTo(crown, host);

    Server_Card *token = activate(crown);
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(findIn(p, ZoneNames::GRAVE, "Test Crown"), crown); // the cost was paid

    GameEventStorage ges;
    ASSERT_EQ(resolve(p, token, ges), Response::RespOk) << noticeText(ges).toStdString();
    int power = 0;
    int toughness = 0;
    game->eotDeltaOf(p->getPlayerId(), host->getId(), power, toughness);
    EXPECT_EQ(power, 1) << "the host was pumped once";
    EXPECT_EQ(toughness, 1);
    game->eotDeltaOf(p->getPlayerId(), sharer->getId(), power, toughness);
    EXPECT_EQ(power, 1) << "the other Bear shares a creature type";
    EXPECT_EQ(toughness, 1);
    game->eotDeltaOf(p->getPlayerId(), other->getId(), power, toughness);
    EXPECT_EQ(power, 0) << "the Golem shares no creature type";
    EXPECT_EQ(toughness, 0);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    game->eotDeltaOf(p->getPlayerId(), host->getId(), power, toughness);
    EXPECT_EQ(power, 0) << "undo takes the pump back";
    EXPECT_EQ(toughness, 0);
    game->eotDeltaOf(p->getPlayerId(), sharer->getId(), power, toughness);
    EXPECT_EQ(power, 0);
    EXPECT_EQ(toughness, 0);
}

// Crown of Awe grants both protection colours of its `KW$ A & B`.
TEST_F(T8505AttachTest, CrownOfAweGrantsBothProtectionColours)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *host = put(p, "Test Bear");
    Server_Card *awe = put(p, "Test Awe");
    ASSERT_NE(host, nullptr);
    ASSERT_NE(awe, nullptr);
    attachTo(awe, host);

    Server_Card *token = activate(awe);
    ASSERT_NE(token, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, token, ges), Response::RespOk) << noticeText(ges).toStdString();
    const QStringList keywords = game->eotKeywordsOf(p->getPlayerId(), host->getId());
    EXPECT_TRUE(keywords.contains(QStringLiteral("Protection from black"))) << keywords.join(", ").toStdString();
    EXPECT_TRUE(keywords.contains(QStringLiteral("Protection from red"))) << keywords.join(", ").toStdString();
}

// Several legal hosts: the host question comes after the card pick, and the answer attaches the found card there.
TEST_F(T8505AttachTest, ASearchAsksForTheHostAfterTheCardPick)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Sword");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *golem = put(p, "Test Golem");
    Server_Card *quest = put(p, "Test Quest", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(golem, nullptr);
    ASSERT_NE(quest, nullptr);

    GameEventStorage picked;
    ASSERT_EQ(resolve(p, quest, picked), Response::RespOk) << noticeText(picked).toStdString();
    const Event_PromptRequest cardPick = requestOf(picked);
    ASSERT_EQ(cardPick.prompt().options_size(), 1);
    GameEventStorage asked;
    ASSERT_EQ(answer(p, cardPick, 0, asked), Response::RespOk);

    // The host question is the next one, after the card pick.
    const Event_PromptRequest hostPick = requestOf(asked);
    ASSERT_EQ(hostPick.prompt().options_size(), 2);
    const int golemOption = optionFor(hostPick, golem);
    ASSERT_GE(golemOption, 0);
    GameEventStorage attached;
    ASSERT_EQ(answer(p, hostPick, golemOption, attached), Response::RespOk);

    Server_Card *sword = findIn(p, ZoneNames::TABLE, "Test Sword");
    ASSERT_NE(sword, nullptr);
    EXPECT_EQ(sword->getParentCard(), golem);
    EXPECT_NE(sword->getParentCard(), bear);

    ASSERT_EQ(undoResolve(p), Response::RespOk) << "the search and the attach undo as one unit";
    EXPECT_EQ(findIn(p, ZoneNames::TABLE, "Test Sword"), nullptr);
    EXPECT_NE(findIn(p, ZoneNames::DECK, "Test Sword"), nullptr);
    EXPECT_EQ(golem->getParentCard(), nullptr);
}

// One legal host: it is taken without a second question.
TEST_F(T8505AttachTest, ASingleHostIsTakenWithoutAQuestion)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Sword");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *quest = put(p, "Test Quest", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(quest, nullptr);

    GameEventStorage picked;
    ASSERT_EQ(resolve(p, quest, picked), Response::RespOk) << noticeText(picked).toStdString();
    const Event_PromptRequest cardPick = requestOf(picked);
    ASSERT_EQ(cardPick.prompt().options_size(), 1);
    GameEventStorage asked;
    ASSERT_EQ(answer(p, cardPick, 0, asked), Response::RespOk);

    Server_Card *sword = findIn(p, ZoneNames::TABLE, "Test Sword");
    ASSERT_NE(sword, nullptr);
    EXPECT_EQ(sword->getParentCard(), bear);
}

// No legal host: the found card still enters, unattached, and no host question is asked.
TEST_F(T8505AttachTest, WithNoHostTheFoundCardEntersUnattached)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Sword");
    Server_Card *quest = put(p, "Test Quest", ZoneNames::STACK);
    ASSERT_NE(quest, nullptr);

    GameEventStorage picked;
    ASSERT_EQ(resolve(p, quest, picked), Response::RespOk) << noticeText(picked).toStdString();
    const Event_PromptRequest cardPick = requestOf(picked);
    ASSERT_EQ(cardPick.prompt().options_size(), 1);
    GameEventStorage asked;
    ASSERT_EQ(answer(p, cardPick, 0, asked), Response::RespOk);

    Server_Card *sword = findIn(p, ZoneNames::TABLE, "Test Sword");
    ASSERT_NE(sword, nullptr);
    EXPECT_EQ(sword->getParentCard(), nullptr);
}

// `K:Equip:<cost>:<valid>` only limits that equip ability (CR 702.6): a search may attach the Equipment to any
// creature.
TEST_F(T8505AttachTest, AnEquipRestrictionDoesNotLimitOtherEffects)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Restricted Sword");
    Server_Card *legend = put(p, "Test Legend");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *quest = put(p, "Test Quest", ZoneNames::STACK);
    ASSERT_NE(legend, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(quest, nullptr);

    GameEventStorage asked;
    pickTheFoundCard(p, quest, asked);
    const Event_PromptRequest hostPick = requestOf(asked);
    ASSERT_EQ(hostPick.prompt().options_size(), 2) << "both creatures are legal hosts";
    ASSERT_GE(optionFor(hostPick, legend), 0);
    const int bearOption = optionFor(hostPick, bear);
    ASSERT_GE(bearOption, 0);
    GameEventStorage attached;
    ASSERT_EQ(answer(p, hostPick, bearOption, attached), Response::RespOk);

    Server_Card *sword = findIn(p, ZoneNames::TABLE, "Test Restricted Sword");
    ASSERT_NE(sword, nullptr);
    EXPECT_EQ(sword->getParentCard(), bear);
}

// Stonehewer Giant finding Blackblade Reforged (a limited and a plain equip cost) with only nonlegendary creatures.
TEST_F(T8505AttachTest, AGiantAttachesABlackbladeToANonlegendaryCreature)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Blackblade");
    Server_Card *giant = put(p, "Test Giant");
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(giant, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *token = activate(giant);
    ASSERT_NE(token, nullptr);

    GameEventStorage asked;
    pickTheFoundCard(p, token, asked);
    const Event_PromptRequest hostPick = requestOf(asked);
    ASSERT_EQ(hostPick.prompt().options_size(), 2);
    const int bearOption = optionFor(hostPick, bear);
    ASSERT_GE(bearOption, 0);
    GameEventStorage attached;
    ASSERT_EQ(answer(p, hostPick, bearOption, attached), Response::RespOk);
    Server_Card *blade = findIn(p, ZoneNames::TABLE, "Test Blackblade");
    ASSERT_NE(blade, nullptr);
    EXPECT_EQ(blade->getParentCard(), bear);

    ASSERT_EQ(undoResolve(p), Response::RespOk);
    EXPECT_EQ(findIn(p, ZoneNames::TABLE, "Test Blackblade"), nullptr);
    EXPECT_NE(findIn(p, ZoneNames::DECK, "Test Blackblade"), nullptr);
    EXPECT_TRUE(bear->getAttachedCards().isEmpty());
}

// "Can be attached only to a legendary creature" (Konda's Banner) is a real limit, read before the card enters.
TEST_F(T8505AttachTest, AnAttachLimitOfTheFoundCardKeepsIllegalHostsOut)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Banner");
    Server_Card *legend = put(p, "Test Legend");
    ASSERT_NE(legend, nullptr);
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    Server_Card *quest = put(p, "Test Quest", ZoneNames::STACK);
    ASSERT_NE(quest, nullptr);

    GameEventStorage asked;
    pickTheFoundCard(p, quest, asked);
    Server_Card *banner = findIn(p, ZoneNames::TABLE, "Test Banner");
    ASSERT_NE(banner, nullptr);
    EXPECT_EQ(banner->getParentCard(), legend) << "only the legendary creature is a legal host";
}

// Creatures that surely can't be equipped (protection, "can't be equipped") are no hosts: it enters unattached.
TEST_F(T8505AttachTest, WithOnlyIllegalHostsTheFoundCardEntersUnattached)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Sword");
    ASSERT_NE(put(p, "Test Pro Artifact"), nullptr);
    ASSERT_NE(put(p, "Test Unequippable"), nullptr);
    Server_Card *quest = put(p, "Test Quest", ZoneNames::STACK);
    ASSERT_NE(quest, nullptr);

    GameEventStorage asked;
    pickTheFoundCard(p, quest, asked);
    EXPECT_EQ(requestOf(asked).prompt().options_size(), 0);
    Server_Card *sword = findIn(p, ZoneNames::TABLE, "Test Sword");
    ASSERT_NE(sword, nullptr);
    EXPECT_EQ(sword->getParentCard(), nullptr);
}

// An Equipment that is a creature can't equip (CR 301.5c), so it enters unattached beside a legal-looking host.
TEST_F(T8505AttachTest, AnEquipmentCreatureEntersUnattached)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Living Sword");
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    Server_Card *quest = put(p, "Test Quest", ZoneNames::STACK);
    ASSERT_NE(quest, nullptr);

    GameEventStorage asked;
    pickTheFoundCard(p, quest, asked);
    Server_Card *sword = findIn(p, ZoneNames::TABLE, "Test Living Sword");
    ASSERT_NE(sword, nullptr);
    EXPECT_EQ(sword->getParentCard(), nullptr);
}

// A bestowed creature card is an Aura while attached: it is no host, and it doesn't stop the search.
TEST_F(T8505AttachTest, AnAttachedCreatureCardIsSkipped)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Sword");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *bestowed = put(p, "Test Golem");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(bestowed, nullptr);
    attachTo(bestowed, bear);
    Server_Card *quest = put(p, "Test Quest", ZoneNames::STACK);
    ASSERT_NE(quest, nullptr);

    GameEventStorage asked;
    pickTheFoundCard(p, quest, asked);
    Server_Card *sword = findIn(p, ZoneNames::TABLE, "Test Sword");
    ASSERT_NE(sword, nullptr) << noticeText(asked).toStdString();
    EXPECT_EQ(sword->getParentCard(), bear) << "the only host left is taken without a question";
}

// A creature the server can't judge refuses the search with a message, instead of leaving the card unattached.
TEST_F(T8505AttachTest, AHostTheServerCantJudgeRefusesTheSearch)
{
    startGame();
    Server_Player *p = players[0];
    onlyEquipmentInLibrary(p, "Test Sword");
    ASSERT_NE(put(p, "Test Unclear"), nullptr);
    Server_Card *quest = put(p, "Test Quest", ZoneNames::STACK);
    ASSERT_NE(quest, nullptr);

    GameEventStorage asked;
    pickTheFoundCard(p, quest, asked, Response::RespContextError);
    const QString notice = noticeText(asked);
    EXPECT_TRUE(notice.contains(QStringLiteral("Test Unclear"))) << notice.toStdString();
    EXPECT_FALSE(notice.contains(QStringLiteral("Test Sword"))) << "the found card is private";
    EXPECT_EQ(findIn(p, ZoneNames::TABLE, "Test Sword"), nullptr);
    EXPECT_NE(findIn(p, ZoneNames::DECK, "Test Sword"), nullptr);
}

} // namespace
