// Present fields of the wrong type fail rather than silently becoming zero.
#pragma once
#include "Geometry.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QUuid>
#include <QVariant>
#include <cmath>
#include <optional>
#include <stdexcept>
namespace dogsc::json {
[[noreturn]] inline void fail(const QString &key) {
    throw std::invalid_argument(("Invalid project field: " + key).toStdString());
}
inline bool present(const QJsonObject &o, const QString &key) {
    return o.contains(key) && !o[key].isNull();
}
inline double number(const QJsonObject &o, const QString &key, double fallback) {
    if (!present(o, key))
        return fallback;
    if (!o[key].isDouble())
        fail(key);
    return o[key].toDouble();
}
inline double requiredNumber(const QJsonObject &o, const QString &key) {
    if (!present(o, key))
        fail(key);
    return number(o, key, 0);
}
inline qint64 requiredInteger(const QJsonObject &o, const QString &key) {
    if (!present(o, key) || !o[key].isDouble())
        fail(key);
    const auto variant = o[key].toVariant();
    if (variant.metaType().id() == QMetaType::LongLong)
        return o[key].toInteger();
    const double value = o[key].toDouble();
    if (!std::isfinite(value) || std::trunc(value) != value || value < -9223372036854775808.0 ||
        value >= 9223372036854775808.0)
        fail(key);
    return static_cast<qint64>(value);
}
inline qint64 integer(const QJsonObject &o, const QString &key, qint64 fallback) {
    if (!present(o, key))
        return fallback;
    return requiredInteger(o, key);
}
inline QString string(const QJsonObject &o, const QString &key, const QString &fallback = {}) {
    if (!present(o, key))
        return fallback;
    if (!o[key].isString())
        fail(key);
    return o[key].toString();
}
inline QString requiredString(const QJsonObject &o, const QString &key) {
    if (!present(o, key))
        fail(key);
    return string(o, key, {});
}
inline bool boolean(const QJsonObject &o, const QString &key, bool fallback) {
    if (!present(o, key))
        return fallback;
    if (!o[key].isBool())
        fail(key);
    return o[key].toBool();
}
inline QJsonObject object(const QJsonObject &o, const QString &key) {
    if (!present(o, key))
        return {};
    if (!o[key].isObject())
        fail(key);
    return o[key].toObject();
}
inline QJsonObject requiredObject(const QJsonObject &o, const QString &key) {
    if (!present(o, key))
        fail(key);
    return object(o, key);
}
inline QJsonArray array(const QJsonObject &o, const QString &key) {
    if (!present(o, key))
        return {};
    if (!o[key].isArray())
        fail(key);
    return o[key].toArray();
}
inline CompositionPoint point(const QJsonObject &o, const QString &key, CompositionPoint fallback) {
    if (!present(o, key))
        return fallback;
    const auto p = object(o, key);
    return {requiredNumber(p, "x"), requiredNumber(p, "y")};
}
inline QJsonObject encodePoint(CompositionPoint p) {
    return {{"x", p.x}, {"y", p.y}};
}
inline std::optional<double> optionalNumber(const QJsonObject &o, const QString &key) {
    return present(o, key) ? std::optional{number(o, key, 0)} : std::nullopt;
}
inline int choice(const QString &text, const QStringList &choices, const QString &key) {
    const auto index = choices.indexOf(text);
    if (index < 0)
        fail(key);
    return static_cast<int>(index);
}
template <class E>
E enumeration(const QJsonObject &o, const QString &key, const QStringList &choices, E fallback) {
    if (!present(o, key))
        return fallback;
    return static_cast<E>(choice(requiredString(o, key), choices, key));
}
template <class E> QString label(E value, const QStringList &choices) {
    return choices.at(static_cast<int>(value));
}
inline void encodeOptional(QJsonObject &o, const QString &key, std::optional<double> value) {
    if (value)
        o[key] = *value;
}
inline QString uuid(const QJsonObject &o, const QString &key, bool generateIfMissing = false) {
    if (!present(o, key)) {
        if (generateIfMissing)
            return QUuid::createUuid().toString(QUuid::WithoutBraces).toUpper();
        fail(key);
    }
    const QString text = requiredString(o, key);
    const QUuid id(text);
    if (id.isNull() && text.toLower() != "00000000-0000-0000-0000-000000000000")
        fail(key);
    if (text.size() != 36)
        fail(key);
    return id.toString(QUuid::WithoutBraces).toUpper();
}
} // namespace dogsc::json
