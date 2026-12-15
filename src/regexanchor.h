#pragma once
#include <QRegularExpression>

#if QT_VERSION >= QT_VERSION_CHECK(6,0,0)
inline constexpr auto anchorAtOffset=QRegularExpression::AnchorAtOffsetMatchOption;
#else
inline constexpr auto anchorAtOffset=QRegularExpression::AnchoredMatchOption;
#endif
