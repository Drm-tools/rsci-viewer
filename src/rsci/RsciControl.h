#pragma once
#include <QByteArray>
#include <QtGlobal>
#include <utility>

// RX_CTRL: the commands of ETSI TS 102 349 clause 6.5.
namespace rsci::control {

struct Command {
    QByteArray tag;   // four characters
    QByteArray value;
};

Command activate(bool on);                      // cact
Command frequency(quint32 hz);                  // cfre
Command demodulation(const QByteArray &type);   // cdmo, e.g. "drm_"
Command bandwidth(double khz, bool atLeast);    // cbwg if atLeast, else cbws
Command service(int shortId);                   // cser
Command recordIq(bool start);                   // crec
Command recordProfile(char profile, bool start); // crec
Command profile(char profile);                  // cpro; '0' switches the output off

// The RSCI revision (major, minor) that introduced this command with this value.
std::pair<int, int> definedSince(const Command &command);

// A complete AF packet with *ptr and the command. `major` and `minor` are the RSCI revision.
QByteArray packet(const Command &command, quint16 seq, int major, int minor);

} // namespace rsci::control
