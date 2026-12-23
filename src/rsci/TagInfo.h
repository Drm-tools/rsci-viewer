#pragma once
#include <QByteArray>
#include <QString>

namespace rsci {

// The name that ETSI TS 102 349 gives a tag, e.g. "Delay window" for "rdel".
// Empty for unknown tags.
QString tagDescription(const QByteArray &name);

} // namespace rsci
