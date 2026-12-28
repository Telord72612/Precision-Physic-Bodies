// FingerWrap.h - rules and helpers without a Havok body of their own
#pragma once

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <tuple>
#include <vector>

#pragma push_macro("min")
#pragma push_macro("max")
#undef min
#undef max

namespace FingerWrap {

    struct P3 {
        float x{ 0.0F }, y{ 0.0F }, z{ 0.0F };
        constexpr P3 operator+(const P3& a) const { return P3{ x + a.x, y + a.y, z + a.z }; }
        constexpr P3 operator-(const P3& a) const { return P3{ x - a.x, y - a.y, z - a.z }; }
        constexpr P3 operator*(float s) const { return P3{ x * s, y * s, z * s }; }
        constexpr P3 operator/(float s) const { return operator*(1.0F / s); }
        constexpr P3 operator-() const { return P3{ -x, -y, -z }; }
        constexpr P3& operator+=(const P3& a) { x += a.x; y += a.y; z += a.z; return *this; }
    };

    struct SavedFingerData {
        float curveVal;
        float angle;
        float fingerLength;
    };

    constexpr float g_minAllowedFingerAngle = 0.0f;

#pragma warning(push)
#pragma warning(disable : 4305)
#include "FingerCurveData.inc"
#pragma warning(pop)

    template <class A, class B>
    inline auto min(A a, B b) { return a < b ? a : b; }
    template <class A, class B>
    inline auto max(A a, B b) { return a > b ? a : b; }

    struct Point2 {
        float x;
        float y;
        Point2() { x = 0.0f; y = 0.0f; }
        Point2(float X, float Y) : x(X), y(Y) {}
        Point2 operator-(const Point2& pt) const { return Point2(x - pt.x, y - pt.y); }
        Point2 operator+(const Point2& pt) const { return Point2(x + pt.x, y + pt.y); }
        Point2 operator*(float scalar) const { return Point2(scalar * x, scalar * y); }
    };

    struct TriangleData {
        P3 v0{}, v1{}, v2{};
    };

    struct Intersection {
        float        angle;
        std::int32_t triangleIndex;
    };

    inline float VectorLengthSquared(const P3& vec) { return vec.x * vec.x + vec.y * vec.y + vec.z * vec.z; }
    inline float VectorLengthSquared(const Point2& vec) { return vec.x * vec.x + vec.y * vec.y; }
    inline float VectorLength(const P3& vec) { return sqrtf(VectorLengthSquared(vec)); }
    inline float VectorLength(const Point2& vec) { return sqrtf(VectorLengthSquared(vec)); }
    inline float DotProduct(const P3& vec1, const P3& vec2) { return vec1.x * vec2.x + vec1.y * vec2.y + vec1.z * vec2.z; }
    inline float DotProduct(const Point2& vec1, const Point2& vec2) { return vec1.x * vec2.x + vec1.y * vec2.y; }
    inline P3 VectorNormalized(const P3& vec) { float length = VectorLength(vec); return length > 0.0f ? vec / length : P3(); }
    inline P3 CrossProduct(const P3& vec1, const P3& vec2)
    {
        P3 result;
        result.x = vec1.y * vec2.z - vec1.z * vec2.y;
        result.y = vec1.z * vec2.x - vec1.x * vec2.z;
        result.z = vec1.x * vec2.y - vec1.y * vec2.x;
        return result;
    }

    constexpr int g_numFingerVals = static_cast<int>(std::size(g_fingerTipVals[0]));

    inline int LookupFingerByAngle(const SavedFingerData fingerVals[], float desiredAngle, SavedFingerData* out)
    {
        int size = g_numFingerVals;

        if (desiredAngle < fingerVals[0].angle) {

            *out = fingerVals[0];
            return 0;
        }

        for (int i = 0; i < size; i++) {
            if (i == size - 1) {
                *out = fingerVals[i];
                return i;
            }

            float angle = fingerVals[i].angle;
            float nextAngle = fingerVals[i + 1].angle;

            if (desiredAngle >= angle && desiredAngle < nextAngle) {
                *out = fingerVals[i];
                return i;
            }
        }

        return -1;
    }

    inline P3 RotateVectorByAxisAngle(const P3& vector, const P3& axis, float angle)
    {

        float cosTheta = cosf(angle);
        return vector * cosTheta + (CrossProduct(axis, vector) * sinf(angle)) + axis * DotProduct(axis, vector) * (1.0f - cosTheta);
    }

    inline Point2 GetClosestPointOnLineSegment(const Point2& start, const Point2& end, const Point2& point)
    {
        float l2 = VectorLengthSquared(end - start);
        if (l2 == 0.0) return start;
        float t = max(0, min(1, DotProduct(point - start, end - start) / l2));
        Point2 projection = start + (end - start) * t;
        return projection;
    }

    inline float LineSegmentLineSegmentDistance(const Point2& a, const Point2& b, const Point2& c, const Point2& d)
    {
        return min(
            VectorLength(GetClosestPointOnLineSegment(c, d, a) - a),
            min(
                VectorLength(GetClosestPointOnLineSegment(c, d, b) - b),
                min(
                    VectorLength(GetClosestPointOnLineSegment(a, b, c) - c),
                    VectorLength(GetClosestPointOnLineSegment(a, b, d) - d)
                )
            )
        );
    }

    inline bool LineSegmentIntersectsLineSegment(const Point2& p0, const Point2& p1, const Point2& p2, const Point2& p3, Point2* intersection)
    {
        Point2 s1 = p1 - p0;
        Point2 s2 = p3 - p2;

        float det = (-s2.x * s1.y + s1.x * s2.y);
        if (fabsf(det) < 0.0000001)
            return false;

        float s = (-s1.y * (p0.x - p2.x) + s1.x * (p0.y - p2.y)) / det;
        float t = (s2.x * (p0.y - p2.y) - s2.y * (p0.x - p2.x)) / det;

        if (s >= 0 && s <= 1 && t >= 0 && t <= 1)
        {

            if (intersection) {
                *intersection = p0 + s1 * t;
            }
            return true;
        }

        return false;
    }

    inline bool PlaneIntersectsLineSegment(const P3& planePoint, const P3& planeNormal, const P3& segmentStart, const P3& segmentFinish, P3& outPoint)
    {
        P3 edge = segmentFinish - segmentStart;
        float edgeLength = VectorLength(edge);
        P3 ray = edgeLength ? edge / edgeLength : P3();

        float d = DotProduct(planeNormal, planePoint);

        float normalDotRay = DotProduct(planeNormal, ray);
        if (abs(normalDotRay) < 0.0000001) {
            return false;
        }

        float x = (d - DotProduct(planeNormal, segmentStart)) / normalDotRay;

        if (x < 0 || x > edgeLength) {

            return false;
        }

        outPoint = segmentStart + ray * x;
        return true;
    }

    inline int CircleIntersectsTriangle(const P3& circleCenter,
        const P3& circleNormal,
        float circleRadius,
        const TriangleData& triangle,
        P3& outIntersectionPoint1,
        P3& outIntersectionPoint2)
    {
        P3 vertex0 = triangle.v0;
        P3 vertex1 = triangle.v1;
        P3 vertex2 = triangle.v2;

        P3 edge1Intersection, edge2Intersection, edge3Intersection;
        bool edge1Intersects = PlaneIntersectsLineSegment(circleCenter, circleNormal, vertex0, vertex1, edge1Intersection);
        bool edge2Intersects = PlaneIntersectsLineSegment(circleCenter, circleNormal, vertex0, vertex2, edge2Intersection);
        if (!edge1Intersects && !edge2Intersects) {
            return 0;
        }
        bool edge3Intersects = PlaneIntersectsLineSegment(circleCenter, circleNormal, vertex1, vertex2, edge3Intersection);

        int numIntersections = edge1Intersects + edge2Intersects + edge3Intersects;
        if (numIntersections < 2) {
            return 0;
        }

        P3 d, p;
        float edgeLength;
        if (edge1Intersects && edge2Intersects) {
            P3 edge = edge2Intersection - edge1Intersection;
            edgeLength = VectorLength(edge);
            d = edgeLength ? edge / edgeLength : P3();
            p = edge1Intersection - circleCenter;
        }
        else if (edge1Intersects && edge3Intersects) {
            P3 edge = edge3Intersection - edge1Intersection;
            edgeLength = VectorLength(edge);
            d = edgeLength ? edge / edgeLength : P3();
            p = edge1Intersection - circleCenter;
        }
        else if (edge2Intersects && edge3Intersects) {
            P3 edge = edge3Intersection - edge2Intersection;
            edgeLength = VectorLength(edge);
            d = edgeLength ? edge / edgeLength : P3();
            p = edge2Intersection - circleCenter;
        }
        else {

            return 0;
        }

        float pDotd = DotProduct(p, d);
        float dLength2 = VectorLengthSquared(d);
        float pLength2 = VectorLengthSquared(p);
        float discriminant = pDotd * pDotd - dLength2 * (pLength2 - circleRadius * circleRadius);
        if (discriminant < 0) {
            return 0;
        }
        float t1 = (-pDotd + sqrtf(discriminant)) / dLength2;
        float t2 = (-pDotd - sqrtf(discriminant)) / dLength2;

        bool t1IsOnSegment = t1 >= 0 && t1 <= edgeLength;
        bool t2IsOnSegment = t2 >= 0 && t2 <= edgeLength;

        if (t1IsOnSegment && t2IsOnSegment) {

            outIntersectionPoint1 = circleCenter + p + d * t1;
            outIntersectionPoint2 = circleCenter + p + d * t2;
            return 2;
        }
        else if (t1IsOnSegment) {

            outIntersectionPoint1 = circleCenter + p + d * t1;
            return 1;
        }
        else if (t2IsOnSegment) {

            outIntersectionPoint1 = circleCenter + p + d * t2;
            return 1;
        }

        return 0;
    }

    inline std::tuple<bool, bool, bool> FingerIntersectsTriangle(int fingerIndex,
        const P3& fingerCenter,
        const P3& fingerNormal,
        const P3& zeroAngleVector,
        float handScale,
        float nodeScale,
        const TriangleData& triangle,
        float& outTipAngle,
        float& outOuterAngle,
        float& outInnerAngle)
    {
        P3 vertex0 = triangle.v0;
        P3 vertex1 = triangle.v1;
        P3 vertex2 = triangle.v2;

        P3 edge1Intersection, edge2Intersection, edge3Intersection;
        bool edge1Intersects = PlaneIntersectsLineSegment(fingerCenter, fingerNormal, vertex0, vertex1, edge1Intersection);
        bool edge2Intersects = PlaneIntersectsLineSegment(fingerCenter, fingerNormal, vertex0, vertex2, edge2Intersection);
        if (!edge1Intersects && !edge2Intersects) {
            return { false, false, false };
        }
        bool edge3Intersects = PlaneIntersectsLineSegment(fingerCenter, fingerNormal, vertex1, vertex2, edge3Intersection);

        int numIntersections = edge1Intersects + edge2Intersects + edge3Intersects;
        if (numIntersections < 2) {
            return { false, false, false };
        }

        P3 d, p;
        float edgeLength;
        if (edge1Intersects && edge2Intersects) {
            P3 edge = edge2Intersection - edge1Intersection;
            edgeLength = VectorLength(edge);
            d = edgeLength ? edge / edgeLength : P3();
            p = edge1Intersection - fingerCenter;
        }
        else if (edge1Intersects && edge3Intersects) {
            P3 edge = edge3Intersection - edge1Intersection;
            edgeLength = VectorLength(edge);
            d = edgeLength ? edge / edgeLength : P3();
            p = edge1Intersection - fingerCenter;
        }
        else if (edge2Intersects && edge3Intersects) {
            P3 edge = edge3Intersection - edge2Intersection;
            edgeLength = VectorLength(edge);
            d = edgeLength ? edge / edgeLength : P3();
            p = edge2Intersection - fingerCenter;
        }
        else {

            return { false, false, false };
        }

        P3 edgeStart = p;
        P3 edgeEnd = p + d * edgeLength;

        float startAngle = acosf(DotProduct(VectorNormalized(edgeStart), zeroAngleVector));
        if (DotProduct(fingerNormal, CrossProduct(zeroAngleVector, edgeStart)) < 0) {

            startAngle *= -1;
        }

        float endAngle = acosf(DotProduct(VectorNormalized(edgeEnd), zeroAngleVector));
        if (DotProduct(fingerNormal, CrossProduct(zeroAngleVector, edgeEnd)) < 0) {
            endAngle *= -1;
        }

        float scale = handScale / nodeScale;

        auto CurveCheck = [=, &fingerNormal, &zeroAngleVector, &vertex0, &vertex1, &vertex2]
        (const SavedFingerData fingerVals[], float startAngle, float endAngle, float& outAngle) -> bool
        {
            bool crossesBehind = false;
            float smallestAngle = min(startAngle, endAngle);
            float minAllowedAngle = fingerVals[0].angle + g_minAllowedFingerAngle;

            auto CircleIntersection = [&]() -> bool
            {
                P3 circleIntersection1, circleIntersection2;
                int numCircleIntersections = CircleIntersectsTriangle(fingerCenter, fingerNormal, fingerVals[0].fingerLength * scale, triangle, circleIntersection1, circleIntersection2);
                if (numCircleIntersections > 0) {
                    P3 triNormal = VectorNormalized(CrossProduct(vertex1 - vertex0, vertex2 - vertex1));
                    if (numCircleIntersections > 1) {
                        P3 centerToIntersect1 = circleIntersection1 - fingerCenter;
                        P3 centerToIntersect2 = circleIntersection2 - fingerCenter;

                        float angle1 = acosf(DotProduct(VectorNormalized(centerToIntersect1), zeroAngleVector));
                        float angle2 = acosf(DotProduct(VectorNormalized(centerToIntersect2), zeroAngleVector));

                        P3 tangent1 = CrossProduct(fingerNormal, centerToIntersect1);
                        P3 tangent2 = CrossProduct(fingerNormal, centerToIntersect2);

                        bool angle1Smaller = angle1 <= angle2;
                        float smallerAngle = angle1Smaller ? angle1 : angle2;
                        float largerAngle = angle1Smaller ? angle2 : angle1;
                        P3 smallerAngleTangent = angle1Smaller ? tangent1 : tangent2;
                        P3 largerAngleTangent = angle1Smaller ? tangent2 : tangent1;
                        P3 smallerAngleCenterToIntersect = angle1Smaller ? centerToIntersect1 : centerToIntersect2;
                        P3 largerAngleCenterToIntersect = angle1Smaller ? centerToIntersect2 : centerToIntersect1;

                        if (DotProduct(triNormal, smallerAngleTangent) <= 0) {
                            float angle = smallerAngle;
                            if (DotProduct(fingerNormal, CrossProduct(zeroAngleVector, smallerAngleCenterToIntersect)) < 0) {

                                angle *= -1;
                            }

                            if (angle > 0) {

                                return false;
                            }

                            outAngle = angle;
                            return true;
                        }
                        else if (DotProduct(triNormal, largerAngleTangent) <= 0) {
                            float angle = -largerAngle;
                            outAngle = angle;
                            return true;
                        }
                        (void)largerAngleCenterToIntersect;
                    }
                    else {
                        P3 centerToIntersect = circleIntersection1 - fingerCenter;
                        P3 tangent = CrossProduct(fingerNormal, centerToIntersect);

                        if (DotProduct(triNormal, tangent) <= 0) {
                            float angle = acosf(DotProduct(VectorNormalized(centerToIntersect), zeroAngleVector));
                            if (DotProduct(fingerNormal, CrossProduct(zeroAngleVector, centerToIntersect)) < 0) {

                                angle *= -1;
                            }

                            if (angle > 0) {

                                return false;
                            }

                            outAngle = angle;
                            return true;
                        }
                    }
                }
                return false;
            };

            if (max(startAngle, endAngle) < minAllowedAngle) {

                return CircleIntersection();
            }
            else {
                if (smallestAngle < minAllowedAngle) {

                    crossesBehind = true;
                }
            }

            bool startSmaller = startAngle < endAngle;
            float smallerAngle = startSmaller ? startAngle : endAngle;
            float largerAngle = startSmaller ? endAngle : startAngle;

            float lengthAtSmallerAngle = startSmaller ? VectorLength(edgeStart) : VectorLength(edgeEnd);
            float lengthAtLargerAngle = startSmaller ? VectorLength(edgeEnd) : VectorLength(edgeStart);

            Point2 smallerAnglePt = Point2(cosf(smallerAngle), sinf(smallerAngle)) * lengthAtSmallerAngle;
            Point2 largerAnglePt = Point2(cosf(largerAngle), sinf(largerAngle)) * lengthAtLargerAngle;

            float radiusAtSmallerAngle = -1.0f, radiusAtLargerAngle = -1.0f;
            SavedFingerData fingerData;
            int smallerIndex = LookupFingerByAngle(fingerVals, smallerAngle, &fingerData);
            radiusAtSmallerAngle = fingerData.fingerLength;
            radiusAtSmallerAngle *= scale;

            int largerIndex = LookupFingerByAngle(fingerVals, largerAngle, &fingerData);
            radiusAtLargerAngle = fingerData.fingerLength;
            radiusAtLargerAngle *= scale;

            if (lengthAtSmallerAngle > radiusAtSmallerAngle || lengthAtLargerAngle > radiusAtLargerAngle) {

                int end = min(largerIndex, g_numFingerVals - 2);
                for (int i = smallerIndex; i <= end; i++) {
                    float angle = fingerVals[i].angle;
                    float length = fingerVals[i].fingerLength;
                    length *= scale;

                    float nextAngle = fingerVals[i + 1].angle;
                    float nextLength = fingerVals[i + 1].fingerLength;
                    nextLength *= scale;

                    Point2 currentPt = Point2(cosf(angle), sinf(angle)) * length;
                    Point2 nextPt = Point2(cosf(nextAngle), sinf(nextAngle)) * nextLength;

                    Point2 intersection;
                    if (LineSegmentIntersectsLineSegment(smallerAnglePt, largerAnglePt, currentPt, nextPt, &intersection) ||
                        LineSegmentLineSegmentDistance(smallerAnglePt, largerAnglePt, currentPt, nextPt) <= 0.015f) {

                        P3 triNormal = VectorNormalized(CrossProduct(vertex1 - vertex0, vertex2 - vertex1));

                        P3 currentPtDiskspace = VectorNormalized(RotateVectorByAxisAngle(zeroAngleVector, fingerNormal, angle)) * length;
                        P3 nextPtDiskspace = VectorNormalized(RotateVectorByAxisAngle(zeroAngleVector, fingerNormal, nextAngle)) * nextLength;
                        P3 tangent = nextPtDiskspace - currentPtDiskspace;

                        if (DotProduct(triNormal, tangent) <= 0) {

                            outAngle = angle;
                            return true;
                        }
                    }
                }
            }
            else {

            }

            if (crossesBehind) {
                return CircleIntersection();
            }

            return false;
        };

        float tipAngle, outerAngle, innerAngle;
        bool tipIntersects = CurveCheck(g_fingerTipVals[fingerIndex], startAngle, endAngle, tipAngle);
        bool outerIntersects = CurveCheck(g_fingerOuterVals[fingerIndex], startAngle, endAngle, outerAngle);
        bool innerIntersects = CurveCheck(g_fingerInnerVals[fingerIndex], startAngle, endAngle, innerAngle);

        outTipAngle = tipAngle;
        outOuterAngle = outerAngle;
        outInnerAngle = innerAngle;
        return { tipIntersects, outerIntersects, innerIntersects };
    }

    inline void GetFingerIntersectionOnGraphicsGeometry(std::vector<Intersection>& tipIntersections, std::vector<Intersection>& outerIntersections, std::vector<Intersection>& innerIntersections,
        const std::vector<TriangleData>& triangles,
        int fingerIndex, float handScale, const P3& center, const P3& normal, const P3& zeroAngleVector)
    {
        for (int i = 0; i < static_cast<int>(triangles.size()); i++) {
            const TriangleData& triangle = triangles[i];

            float tipAngle, outerAngle, innerAngle;
            auto[tipIntersects, outerIntersects, innerIntersects] = FingerIntersectsTriangle(fingerIndex, center, normal, zeroAngleVector, handScale, 1.0f, triangle,
                tipAngle, outerAngle, innerAngle);

            if (tipIntersects) {
                tipIntersections.push_back({ tipAngle, i });
            }
            if (outerIntersects) {
                outerIntersections.push_back({ outerAngle, i });
            }
            if (innerIntersects) {
                innerIntersections.push_back({ innerAngle, i });
            }
        }
    }

    inline bool GetIntersections(const std::vector<TriangleData>& triangles, int fingerIndex, float handScale, const P3& center, const P3& normal, const P3& zeroAngleVector,
        Intersection& outIntersection)
    {
        std::vector<Intersection> tipIntersections, outerIntersections, innerIntersections;

        GetFingerIntersectionOnGraphicsGeometry(tipIntersections, outerIntersections, innerIntersections, triangles, fingerIndex, handScale, center, normal, zeroAngleVector);

        auto visit = [](const Intersection& intersection, Intersection& smallestIntersection)
        {
            float angle = intersection.angle;

            if (angle >= 0 && angle < smallestIntersection.angle) {
                smallestIntersection = { angle, intersection.triangleIndex };
            }
        };

        auto CheckNegativeWithinAngle = [](const std::vector<Intersection>& intersections, float angle) -> std::int32_t
        {

            for (auto& intersection : intersections) {
                float intersectionAngle = intersection.angle;
                if (intersectionAngle < 0 && abs(intersectionAngle) < angle) {
                    return intersection.triangleIndex;
                }
            }
            return -1;
        };

        Intersection innerIntersection{ (std::numeric_limits<float>::max)(), 0 };
        for (Intersection& intersection : innerIntersections) {
            visit(intersection, innerIntersection);
        }
        if (std::int32_t innerNegativeIndex = CheckNegativeWithinAngle(innerIntersections, innerIntersection.angle); innerNegativeIndex >= 0) {
            outIntersection = { -1.f, innerNegativeIndex };
            return true;
        }

        Intersection outerIntersection{ (std::numeric_limits<float>::max)(), 0 };
        for (Intersection& intersection : outerIntersections) {
            visit(intersection, outerIntersection);
        }
        if (std::int32_t outerNegativeIndex = CheckNegativeWithinAngle(outerIntersections, outerIntersection.angle); outerNegativeIndex >= 0) {
            outIntersection = { -1.f, outerNegativeIndex };
            return true;
        }

        Intersection tipIntersection{ (std::numeric_limits<float>::max)(), 0 };
        for (Intersection& intersection : tipIntersections) {
            visit(intersection, tipIntersection);
        }
        if (std::int32_t tipNegativeIndex = CheckNegativeWithinAngle(tipIntersections, tipIntersection.angle);  tipNegativeIndex >= 0) {
            outIntersection = { -1.f, tipNegativeIndex };
            return true;
        }

        float innerVal = -1, outerVal = -1, tipVal = -1;
        SavedFingerData fingerData;
        if (innerIntersection.angle != (std::numeric_limits<float>::max)()) {
            LookupFingerByAngle(g_fingerInnerVals[fingerIndex], innerIntersection.angle, &fingerData);
            innerVal = fingerData.curveVal;
        }
        if (outerIntersection.angle != (std::numeric_limits<float>::max)()) {
            LookupFingerByAngle(g_fingerOuterVals[fingerIndex], outerIntersection.angle, &fingerData);
            outerVal = fingerData.curveVal;
        }
        if (tipIntersection.angle != (std::numeric_limits<float>::max)()) {
            LookupFingerByAngle(g_fingerTipVals[fingerIndex], tipIntersection.angle, &fingerData);
            tipVal = fingerData.curveVal;
        }

        float curveVal = max(innerVal, max(outerVal, tipVal));
        if (curveVal == -1) {
            return false;
        }

        if (curveVal == tipVal) {
            outIntersection = { curveVal, tipIntersection.triangleIndex };
        }
        else if (curveVal == outerVal) {
            outIntersection = { curveVal, outerIntersection.triangleIndex };
        }
        else {
            outIntersection = { curveVal, innerIntersection.triangleIndex };
        }

        return true;
    }

    struct HandXf {
        float R[9]{ 1, 0, 0, 0, 1, 0, 0, 0, 1 };
        float t[3]{};
        float s = 1.f;
    };
    inline P3 RotOf(const float R[9], const P3& p) {
        return P3{ R[0] * p.x + R[1] * p.y + R[2] * p.z, R[3] * p.x + R[4] * p.y + R[5] * p.z, R[6] * p.x + R[7] * p.y + R[8] * p.z };
    }
    inline P3 XfOf(const HandXf& h, const P3& p) { return ((RotOf(h.R, p) * h.s) + P3{ h.t[0], h.t[1], h.t[2] }); }
    struct HandSolve {
        float values[5]{ 1.f, 1.f, 1.f, 1.f, 1.f };
        float raw[6]{};
        bool  altThumb = false;
        int   hits = 0;
    };

    inline HandSolve SolveFingers(const std::vector<TriangleData>& a_tris, const HandXf& a_hand, bool isLeft, float handSize, const P3& palmToPoint)
    {
        HandSolve o;
        float handScale = handSize / 0.85f;

        P3 fingerNormalsWorldspace[6];
        P3 fingerZeroAngleVecsWorldspace[6];
        P3 fingerStartPositionsWorldspace[6];
        for (int i = 0; i < 6; i++) {
            P3 normalHandspace = g_fingerNormals[i];
            P3 zeroAngleVecHandspace = g_fingerZeroAngleVecs[i];
            P3 startPos = g_fingerStartPositions[i];
            if (isLeft) {

                zeroAngleVecHandspace.x *= -1;
                startPos.x *= -1;

                normalHandspace.y *= -1;
                normalHandspace.z *= -1;
            }
            fingerNormalsWorldspace[i] = VectorNormalized(RotOf(a_hand.R, normalHandspace));
            fingerZeroAngleVecsWorldspace[i] = VectorNormalized(RotOf(a_hand.R, zeroAngleVecHandspace));
            fingerStartPositionsWorldspace[i] = XfOf(a_hand, startPos);
        }

        auto FingerCheck = [&](int fingerIndex) -> float
        {
            P3 zeroAngleVectorWorldspace = fingerZeroAngleVecsWorldspace[fingerIndex];
            P3 normalWorldspace = fingerNormalsWorldspace[fingerIndex];
            P3 startFingerPos = fingerStartPositionsWorldspace[fingerIndex];

            startFingerPos += palmToPoint;

            Intersection intersection;
            bool intersects = GetIntersections(a_tris, fingerIndex, handScale, startFingerPos, normalWorldspace, zeroAngleVectorWorldspace,
                intersection);

            if (intersects) {
                return intersection.angle;
            }

            return 0.0f;
        };

        float fingerData[5];
        for (int i = 0; i < static_cast<int>(std::size(fingerData)); i++) {
            fingerData[i] = FingerCheck(i);
            o.raw[i] = fingerData[i];
        }

        bool useAlternateThumbCurve = false;
        for (int i = 0; i < 5; i++) {
            float curveVal = fingerData[i];

            if (i == 0) {

                if (curveVal <= 0.0f) {
                    float alternateCurveVal = FingerCheck(5);
                    o.raw[5] = alternateCurveVal;
                    if (alternateCurveVal > 0 || (alternateCurveVal == 0.0f && curveVal == 0.0f)) {

                        curveVal = alternateCurveVal;
                        useAlternateThumbCurve = true;
                    }
                }
            }

            if (curveVal < 0) {

                o.values[i] = 1.f;
            }
            else {

                o.values[i] = curveVal;
            }

            o.values[i] = max(0.2f, o.values[i]);
        }
        o.altThumb = useAlternateThumbCurve;
        for (int i = 0; i < 5; i++) o.hits += o.raw[i] != 0.0f ? 1 : 0;
        return o;
    }

    inline int ShaftTube(const float (*a_A)[3], const float (*a_B)[3], const float* a_R, int a_n, int a_sides, const float a_shift[3], std::vector<TriangleData>& o_tris)
    {
        o_tris.clear();
        if (a_sides < 3) return 0;
        constexpr float kTwoPi = 6.2831853f;
        for (int k = 0; k < a_n; ++k) {
            const float u0[3] = { a_A[k][0] - a_B[k][0], a_A[k][1] - a_B[k][1], a_A[k][2] - a_B[k][2] };
            const float L = std::sqrt(u0[0] * u0[0] + u0[1] * u0[1] + u0[2] * u0[2]);
            const float r = a_R[k];
            if (!(L > 1e-6f) || !(r > 0.f) || !std::isfinite(L) || !std::isfinite(r)) continue;
            const float u[3] = { u0[0] / L, u0[1] / L, u0[2] / L };

            const int   ax = (std::fabs(u[0]) <= std::fabs(u[1]) && std::fabs(u[0]) <= std::fabs(u[2])) ? 0 : (std::fabs(u[1]) <= std::fabs(u[2]) ? 1 : 2);
            const float w[3] = { ax == 0 ? 1.f : 0.f, ax == 1 ? 1.f : 0.f, ax == 2 ? 1.f : 0.f };
            float e1[3] = { u[1] * w[2] - u[2] * w[1], u[2] * w[0] - u[0] * w[2], u[0] * w[1] - u[1] * w[0] };
            const float l1 = std::sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
            if (!(l1 > 1e-6f)) continue;
            for (float& c : e1) c /= l1;
            const float e2[3] = { u[1] * e1[2] - u[2] * e1[1], u[2] * e1[0] - u[0] * e1[2], u[0] * e1[1] - u[1] * e1[0] };
            auto ring = [&](const float* c, int j) {
                const float a = kTwoPi * static_cast<float>(j % a_sides) / static_cast<float>(a_sides), ca = std::cos(a), sa = std::sin(a);
                return P3{ c[0] + r * (ca * e1[0] + sa * e2[0]) + a_shift[0], c[1] + r * (ca * e1[1] + sa * e2[1]) + a_shift[1], c[2] + r * (ca * e1[2] + sa * e2[2]) + a_shift[2] };
            };
            for (int j = 0; j < a_sides; ++j) {
                const P3 b0 = ring(a_B[k], j), b1 = ring(a_B[k], j + 1), t0 = ring(a_A[k], j), t1 = ring(a_A[k], j + 1);
                o_tris.push_back(TriangleData{ b0, b1, t1 });
                o_tris.push_back(TriangleData{ b0, t1, t0 });
            }
        }
        return static_cast<int>(o_tris.size());
    }
}

#pragma pop_macro("max")
#pragma pop_macro("min")
