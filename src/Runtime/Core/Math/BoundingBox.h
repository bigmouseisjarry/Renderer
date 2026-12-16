#pragma once

#include "Math.h"

//AABB和视锥剔除参照Picolo
class AxisAlignedBox
{
public:
    AxisAlignedBox() {};
    AxisAlignedBox(const Vec3& center, const Vec3& halfExtent);
    ~AxisAlignedBox() {};

    void Merge(const Vec3& newPoint);
    void Merge(const AxisAlignedBox& other);
    void Update(const Vec3& center, const Vec3& halfExtent);

    inline Vec3 GetCenter() const      { return center; }
    inline Vec3 GetHalfExtent() const  { return halfExtent; }
    inline Vec3 GetMinCorner() const   { return minCorner; }
    inline Vec3 GetMaxCorner() const   { return maxCorner; }

private:
    Vec3 center = Vec3::Zero();
    Vec3 halfExtent = Vec3::Zero();
    Vec3 maxCorner = Vec3::Constant(std::numeric_limits<float>::max());
    Vec3 minCorner = Vec3::Constant(std::numeric_limits<float>::min());
};

struct Frustum
{
    Vec4 planeRight;
    Vec4 planeLeft;
    Vec4 planeTop;
    Vec4 planeBottom;
    Vec4 planeNear;
    Vec4 planeFar;
};

struct BoundingBox
{
    Vec3 maxBound = Vec3::Constant(std::numeric_limits<float>::max());
    float _padding0 = 0.0f;     // GPU端的内存对齐

    Vec3 minBound = Vec3::Constant(std::numeric_limits<float>::min());
    float _padding1 = 0.0f;

    BoundingBox() {}

    BoundingBox(const Vec3& point)
    {
        minBound = point;
        maxBound = point;
    }

    BoundingBox(const Vec3& minv, const Vec3 maxv)
    {
        minBound = minv;
        maxBound = maxv;
    }

    BoundingBox(const AxisAlignedBox& aabb)
    {
        minBound = aabb.GetMinCorner();
        maxBound = aabb.GetMaxCorner();
    }

    void Merge(const BoundingBox& newBox)
    {   
        
        minBound = newBox.maxBound.cwiseMin(minBound).array().floor();
        maxBound = newBox.maxBound.cwiseMax(maxBound).array().ceil();
    }

    void Merge(const Vec3& point)
    {
        // 12-02：去掉向外的floor/ceil取整（旧写法把盒撑到整数格——单位尺度模型的节点盒被撑成整立方体，
        // SortNodes按盒中心排序失效）。现存调用方=NaniteHierarchy节点盒并集，需要的就是精确min/max
        minBound = point.cwiseMin(minBound);
        maxBound = point.cwiseMax(maxBound);
    }
};

struct BoundingSphere
{
    Vec3   center = Vec3::Zero();
    float  radius = 0.0f;

    BoundingSphere() {};

    BoundingSphere(const Vec3& center, const float& radius) 
    {
        this->center = center;
        this->radius = radius;
    };

    BoundingSphere(const std::vector<Vec3>& points);

    BoundingSphere(const std::vector<BoundingSphere>& spheres);

    BoundingSphere(const BoundingBox& box);

    BoundingSphere(const AxisAlignedBox& box);

    BoundingSphere operator+(const BoundingSphere& other);
};

Frustum CreateFrustumFromMatrix(Mat4 mat,
    float     left,
    float     right,
    float     top,
    float     bottom,
    float     near,
    float     far);

bool FrustumIntersectBox(const Frustum& frustum, const BoundingBox& box);

BoundingBox BoundingBoxTransform(const BoundingBox& box, const Mat4& mat);

bool BoxIntersectSphere(const BoundingBox& box, const BoundingSphere& sphere);

bool BoxIntersectBox(const BoundingBox& box1, const BoundingBox& box2);

