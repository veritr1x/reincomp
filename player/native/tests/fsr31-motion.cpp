#include "../fsr31-motion.h"
#include <cassert>

using namespace fsr31;

int main() {
    // A perspective camera far from the origin. At 1280x720 the old
    // float round trip through world space moved still pixels by over a pixel.
    const Matrix projection{1.123f,0,0,0, 0,1.971f,0,0, 0,0,-1.0002f,-1, 0,0,-.20002f,0};
    Matrix view=motion::identity;
    view[12]=-3500.125f;
    view[13]=1354.25f;
    const auto previous=motion::camera(projection,view);
    assert(motion::previousFromCurrent(previous,previous)==motion::identity);

    // Move the camera a fraction of a unit. The shift of a point in
    // normalized device coordinates falls off with its distance.
    const float dx=1.f/128, dy=-1.f/256;
    view[12]-=dx;
    view[13]-=dy;
    const auto current=motion::camera(projection,view);
    const auto transform=motion::previousFromCurrent(previous,current);
    assert(transform);
    const Matrix &h=*transform;
    for (float distance : {.1f,2.f,100.f,500.f}) {
        const float z=projection[14]/distance-projection[10];
        const float x=.37f, y=-.6f;
        auto clip=[&](int i) { return h[i]*x+h[4+i]*y+h[8+i]*z+h[12+i]; };
        assert(std::abs(clip(0)/clip(3)-x-projection[0]*dx/distance)<1e-6f);
        assert(std::abs(clip(1)/clip(3)-y-projection[5]*dy/distance)<1e-6f);
    }

    // A quarter turn needs a pivot swap. Mapping back to the previous
    // view has the opposite direction to the camera's rotation.
    const Matrix turn{0,1,0,0, -1,0,0,0, 0,0,1,0, 0,0,0,1};
    const Matrix undo{0,-1,0,0, 1,0,0,0, 0,0,1,0, 0,0,0,1};
    const auto flat=motion::camera(motion::identity,motion::identity);
    assert(motion::previousFromCurrent(flat,motion::camera(motion::identity,turn))==undo);

    // A degenerate camera must not feed infinities to the motion texture.
    assert(!motion::previousFromCurrent(previous,{}));
    auto invalid=current;
    invalid[5]=std::numeric_limits<double>::quiet_NaN();
    assert(!motion::previousFromCurrent(previous,invalid));
    assert(!motion::previousFromCurrent(invalid,current));
}
