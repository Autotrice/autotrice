/** @file facedown_identity_test.cpp
 *  @brief #4368: one public identity helper for face-down cards. A face-down permanent is a nameless, colourless,
 *         colourless 2/2 creature (CR 708.2): name matches, trigger events, explore, cipher and face-down casts all
 *         use its public identity, and its hidden face never appears in an event, a NameRef or an offer.
 *  @ingroup Tests
 */

#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_trigger_offers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    // Echoing Truth shape: target and every other permanent sharing its name.
    {"truth", "Name:Test Truth\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ TargetOnly | ValidTgts$ Permanent.nonLand | SubAbility$ DBChangeZoneAll\n"
              "SVar:DBChangeZoneAll:DB$ ChangeZoneAll | Origin$ Battlefield | Destination$ Hand | ChangeType$ "
              "TargetedCard.Self,Permanent.NotDefinedTargeted+sharesNameWith Targeted\n"},
    {"willbender", "Name:Test Willbender\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/2\nK:Morph:1 U\n"
                   "T:Mode$ TurnFaceUp | ValidCard$ Card.Self | Execute$ TrigChange | TriggerZones$ Battlefield\n"
                   "SVar:TrigChange:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // A manifested Disturbing Mirth: its own sacrifice trigger must stay hidden; the Devil still sees a sacrifice.
    {"mirth", "Name:Test Mirth\nManaCost:B R\nTypes:Enchantment\n"
              "T:Mode$ Sacrificed | ValidPlayer$ You | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
              "Execute$ TrigDread\n"
              "SVar:TrigDread:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"devil", "Name:Test Devil\nManaCost:1 B R\nTypes:Creature Devil\nPT:3/3\n"
              "T:Mode$ Sacrificed | ValidCard$ Permanent | TriggerZones$ Battlefield | Execute$ TrigGain\n"
              "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // Explore: a face-down creature's hidden face has no explore trigger; the watcher still sees a creature explore.
    {"explore_watcher",
     "Name:Test Explore Watcher\nManaCost:2\nTypes:Artifact\n"
     "T:Mode$ Explores | ValidCard$ Creature.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"explorer", "Name:Test Explorer\nManaCost:1 G\nTypes:Creature Scout\nPT:1/1\n"
                 "T:Mode$ Explores | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigSelf\n"
                 "SVar:TrigSelf:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"},
    {"explore_spell", "Name:Test Explore Spell\nManaCost:1 G\nTypes:Sorcery\n"
                      "A:SP$ Explore | ValidTgts$ Creature\n"},
    // Cipher (CR 702.99a): a face-down permanent is a creature and can be encoded on.
    {"cipher", "Name:Test Cipher\nManaCost:1 U\nTypes:Sorcery\nK:Cipher\n"
               "A:SP$ GainLife | Cost$ 1 U | Defined$ You | LifeAmount$ 3\n"},
    // Face-down cast of a coloured non-creature: the hidden card's colours and name must not leak.
    {"red_sorcery", "Name:Test Red Sorcery\nManaCost:1 R\nColors:red\nTypes:Sorcery\n"},
    {"red_watcher", "Name:Test Red Watcher\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ SpellCast | ValidCard$ Card.Red | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"any_watcher", "Name:Test Any Watcher\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ SpellCast | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Coastal Piracy: a face-down attacker is still a creature you control dealing combat damage to an opponent.
    {"coastal", "Name:Test Coastal Piracy\nManaCost:2 U U\nTypes:Enchantment\n"
                "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Opponent | CombatDamage$ True | "
                "Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Truth", "Test Willbender", "Test Mirth", "Test Devil", "Test Explore Watcher",
                             "Test Explorer", "Test Explore Spell", "Test Cipher", "Test Red Sorcery",
                             "Test Red Watcher", "Test Any Watcher", "Test Coastal Piracy"}) {
        deck.addCard(name, "main");
    }
    // Two of the Willbender shape: the deck helper gives each script wall enough copies for the tests above.
    deck.addCard("Test Willbender", "main");
    deck.addCard("Test Devil", "main");
    deck.addCard("Test Explore Watcher", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class FaceDownIdentityTest : public ::testing::Test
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            if (cards[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index); // hidden zones address a card by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *moved : zone(player, to)->getCards()) {
                if (!before.contains(moved)) {
                    return moved;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Server_Card *aim(Server_Player *player, const QString &name, const Server_Card *target)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        if (!spell) {
            return nullptr;
        }
        Command_CreateArrow cmd;
        cmd.set_start_player_id(player->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
        return spell;
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    static QList<Server_Card *> triggerOffers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static QString where(const Server_Card *card)
    {
        return card->getZone() ? card->getZone()->getName() : QString();
    }

    static QList<QPair<int, const Server_Card *>> hauntLinks(const Server_Game *game)
    {
        QList<QPair<int, const Server_Card *>> result;
        for (const EffectStatic &entry : game->getEffectStatics()) {
            if (entry.hauntLink && !entry.remembered.isEmpty()) {
                result.append({entry.sourceCardId, entry.remembered.first().card});
            }
        }
        return result;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    void answerPrompt(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *response = command.MutableExtension(Command_PromptResponse::ext);
        response->set_prompt_id(pending->promptId);
        response->add_option(option);
        GameEventStorage ges;
        ResponseContainer promptRc(0);
        ASSERT_EQ(player->processGameCommand(command, promptRc, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Attacks with @p attacker against @p defender unblocked and deals combat damage, sending the events to the game.
    void strike(Server_Player *player, Server_Card *attacker, Server_Player *defender)
    {
        ResponseContainer rc(0);
        game->setActivePhase(5); // declare attackers
        {
            Command_DeclareAttacker cmd;
            cmd.set_card_id(attacker->getId());
            cmd.set_defender_player_id(defender->getPlayerId());
            cmd.set_defender_card_id(-1);
            GameEventStorage ges;
            ASSERT_EQ(player->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
            ges.sendToGame(game);
        }
        {
            Command_ConfirmCombat cmd;
            cmd.set_step(Command_ConfirmCombat::ATTACKERS);
            GameEventStorage ges;
            ASSERT_EQ(player->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
            ges.sendToGame(game);
        }
        game->setActivePhase(6); // declare blockers
        {
            Command_ConfirmCombat cmd;
            cmd.set_step(Command_ConfirmCombat::BLOCKERS);
            GameEventStorage ges;
            ASSERT_EQ(defender->cmdConfirmCombat(cmd, rc, ges), Response::RespOk);
            ges.sendToGame(game);
        }
        {
            Command_DealCombatDamage cmd;
            GameEventStorage ges;
            ASSERT_EQ(player->cmdDealCombatDamage(cmd, rc, ges), Response::RespOk);
            ges.sendToGame(game);
        }
    }

    Server_Card *castFaceDown(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        auto *item = cmd->mutable_cards_to_move()->add_card();
        item->set_card_id(card->getId());
        item->set_face_down(true);
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCard(card->getId());
    }
};

TEST_F(FaceDownIdentityTest, EchoingTruthOnAFaceDownWillbenderLeavesTheFaceUpOne)
{
    startGame();
    Server_Card *down = put(players[1], "Test Willbender");
    Server_Card *up = put(players[1], "Test Willbender");
    ASSERT_TRUE(down && up);
    down->setFaceDown(true);
    Server_Card *spell = aim(players[0], "Test Truth", down);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(where(down), QString(ZoneNames::HAND));
    EXPECT_EQ(where(up), QString(ZoneNames::TABLE));
}

TEST_F(FaceDownIdentityTest, ASacrificedManifestedMirthOffersNoOwnTriggerButTheDevilSeesIt)
{
    startGame();
    Server_Card *mirth = put(players[0], "Test Mirth");
    Server_Card *devil = put(players[0], "Test Devil");
    ASSERT_TRUE(mirth && devil);
    mirth->setFaceDown(true);
    // The manifested Mirth is a nameless 2/2 creature: noteSacrificed sees its public face-down identity only.
    game->noteSacrificed(mirth, players[0]->getPlayerId());
    GameEventStorage ges;
    game->offerTriggers(ges);
    const QList<Server_Card *> offers = triggerOffers(players[0]);
    ASSERT_EQ(offers.size(), 1) << "only the Devil's sacrifice trigger";
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Devil"));
    EXPECT_NE(offers.first()->getName(), mirth->getName());
}

TEST_F(FaceDownIdentityTest, AFaceDownCreatureExploringOffersNoHiddenFaceTrigger)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Explorer");
    Server_Card *watcher = put(players[0], "Test Explore Watcher");
    ASSERT_TRUE(explorer && watcher);
    explorer->setFaceDown(true);
    Server_Card *spell = aim(players[0], "Test Explore Spell", explorer);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    if (game->getPendingResolve()) {
        answerPrompt(players[0], 0); // leave the revealed nonland card on top (or put it in the graveyard)
    }
    const QList<Server_Card *> offers = triggerOffers(players[0]);
    ASSERT_EQ(offers.size(), 1) << "the watcher sees a creature explore; the hidden face's own trigger is not offered";
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Explore Watcher"));
}

TEST_F(FaceDownIdentityTest, CipherOffersAFaceDownCreatureAsHost)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear");
    ASSERT_TRUE(host);
    host->setFaceDown(true);
    Server_Card *spell = put(players[0], "Test Cipher", ZoneNames::STACK);
    ASSERT_TRUE(spell);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    Server_Card *encode = offerOn(players[0]);
    ASSERT_NE(encode, nullptr) << "the resolved Cipher spell offers its encode";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], encode), Response::RespOk);
    answerPrompt(players[0], 0); // yes, encode
    answerPrompt(players[0], 0); // the face-down creature is offered
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    const auto links = hauntLinks(game);
    ASSERT_EQ(links.size(), 1);
    EXPECT_EQ(links.first().first, host->getId());
}

TEST_F(FaceDownIdentityTest, CoastalPiracySeesAFaceDownCreatureDealCombatDamageToAnOpponent)
{
    startGame();
    Server_Card *piracy = put(players[0], "Test Coastal Piracy");
    Server_Card *attacker = put(players[0], "Test Bear");
    ASSERT_TRUE(piracy && attacker);
    attacker->setFaceDown(true);
    attacker->setPT(QStringLiteral("2/2")); // the server reads P/T from the client's card state
    strike(players[0], attacker, players[1]);
    const QList<Server_Card *> offers = triggerOffers(players[0]);
    ASSERT_EQ(offers.size(), 1) << "the face-down 2/2 creature is a creature you control that dealt combat damage";
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Coastal Piracy"));
}

TEST_F(FaceDownIdentityTest, AFaceDownCastOfAColouredNonCreatureLeaksNoColourOrName)
{
    startGame();
    Server_Card *devilWatcher = put(players[0], "Test Red Watcher");
    Server_Card *anyWatcher = put(players[0], "Test Any Watcher");
    Server_Card *card = put(players[0], "Test Red Sorcery", ZoneNames::HAND);
    ASSERT_TRUE(devilWatcher && anyWatcher && card);
    Server_Card *spell = castFaceDown(players[0], card);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(spell->getFaceDown());
    const QList<Server_Card *> offers = triggerOffers(players[0]);
    ASSERT_EQ(offers.size(), 1) << "only the any-spell watcher sees the nameless face-down creature spell";
    EXPECT_EQ(offers.first()->getName(), QStringLiteral("Test Any Watcher"));
    // The public facts of the face-down spell: nameless, colourless, a 2/2 creature, and an event/name never
    // mentions the hidden name.
    const rules::CardFacts facts = serverrules::factsOf(server.library, spell, true);
    EXPECT_FALSE(facts.nameKnown);
    EXPECT_TRUE(facts.nameless);
    EXPECT_TRUE(facts.name.isEmpty());
    EXPECT_FALSE(facts.name == QStringLiteral("Test Red Sorcery"));
    EXPECT_TRUE(facts.typesKnown);
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Creature")));
    EXPECT_TRUE(facts.colorsKnown);
    EXPECT_TRUE(facts.colors.isEmpty());
    EXPECT_FALSE(facts.colors.contains(QStringLiteral("Red")));
    const rules::SpellFacts spellFacts = serverrules::spellFactsOf(server.library, spell, true);
    EXPECT_TRUE(spellFacts.colorsKnown);
    EXPECT_TRUE(spellFacts.colors.isEmpty());
    EXPECT_FALSE(spellFacts.card.nameKnown);
    EXPECT_TRUE(spellFacts.card.nameless);
    for (const Server_Card *offer : offers) {
        EXPECT_NE(offer->getName(), QStringLiteral("Test Red Sorcery"));
        EXPECT_FALSE(offer->getAnnotation().contains(QStringLiteral("Test Red Sorcery")));
    }
}

// Source-scan guard: a TriggerEvent identity field is never filled straight from a Server_Card getter outside the
// public-identity helper, and nameRefOf goes through fillNameRefFromFacts rather than reading getName() itself.
TEST(FaceDownIdentityGuardTest, TriggerIdentityAndNameRefsComeFromTheHelper)
{
    QString root;
#ifdef COCKATRICE_SOURCE_DIR
    root = QString::fromUtf8(COCKATRICE_SOURCE_DIR);
#else
    QDir dir = QFileInfo(QString::fromUtf8(__FILE__)).absoluteDir();
    dir.cdUp();
    dir.cdUp();
    root = dir.absolutePath();
#endif
    const QString game =
        QDir(root).filePath(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"));
    const QRegularExpression eventField(
        QStringLiteral(R"(\b(?:event|diesEv|zcEv|championed|connived|counteredEvent|cycled|cast|action|own|)"
                       R"(upkeepEvent|chapterEvent|blocks)\.(?:name|activeFace|providerId|faceDown)\s*=\s*[^;\n]*get(?:Name|ActiveFace|ProviderId|FaceDown)\(\))"));
    ASSERT_TRUE(eventField.isValid()) << eventField.errorString().toStdString();
    ASSERT_TRUE(eventField.match(QStringLiteral("event.name = card->getName();")).hasMatch());
    const QRegularExpression directName(QStringLiteral(R"(\.(?:name|subjectName)\s*=\s*[^;\n]*(?:->|\.)getName\(\))"));
    const QRegularExpression nameRefGetName(
        QStringLiteral(R"(\.(?:names|targetedNames|sourceNameRef|rememberedRef)\b[^;\n]*getName\(\))"));
    const QRegularExpression setCardName(QStringLiteral(R"(\.set_card_name\s*\([^;\n]*getName\s*\(\))"));
    QStringList hits;
    QString effectSupport;
    int scanned = 0;
    QDirIterator it(game, {QStringLiteral("*.cpp"), QStringLiteral("*.h")}, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        QFile file(path);
        ASSERT_TRUE(file.open(QIODevice::ReadOnly)) << path.toStdString();
        const QString name = QFileInfo(path).fileName();
        const QString text = QString::fromUtf8(file.readAll());
        if (name == QStringLiteral("effect_support.cpp")) {
            effectSupport = text;
        }
        ++scanned;
        const QStringList lines = text.split(QLatin1Char('\n'));
        for (int i = 0; i < lines.size(); ++i) {
            const QString trimmed = lines[i].trimmed();
            if (trimmed.startsWith(QLatin1String("//")) || trimmed.startsWith(QLatin1Char('*')) ||
                trimmed.startsWith(QLatin1String("/*")) || lines[i].contains(QLatin1String("hidden-name:"))) {
                continue;
            }
            bool bad = eventField.match(lines[i]).hasMatch() || nameRefGetName.match(lines[i]).hasMatch() ||
                       setCardName.match(lines[i]).hasMatch();
            if (name != QStringLiteral("server_rules_support.cpp")) {
                bad = bad || directName.match(lines[i]).hasMatch();
            }
            if (bad) {
                hits << QStringLiteral("%1:%2|%3").arg(name).arg(i + 1).arg(trimmed);
            }
        }
    }
    EXPECT_GT(scanned, 100) << "the source scan found no server game files; the source root is wrong";
    EXPECT_TRUE(hits.isEmpty()) << hits.join(QLatin1Char('\n')).toStdString();

    const int nameRefAt = effectSupport.indexOf(QStringLiteral("nameRefOf(const rules::CardScriptLibrary"));
    ASSERT_GT(nameRefAt, 0);
    const int nameRefEnd = effectSupport.indexOf(QStringLiteral("\nvoid applyRememberedPlayers"), nameRefAt);
    ASSERT_GT(nameRefEnd, nameRefAt);
    const QString nameRefBody = effectSupport.mid(nameRefAt, nameRefEnd - nameRefAt);
    EXPECT_TRUE(nameRefBody.contains(QStringLiteral("fillNameRefFromFacts")))
        << "nameRefOf must build its NameRef through fillNameRefFromFacts";
    EXPECT_FALSE(nameRefBody.contains(QStringLiteral("getName("))) << "nameRefOf must not read a card's hidden name";
}
