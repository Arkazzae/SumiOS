/* See owner.h. */
#include "owner.h"

static s3_phy_owner_t owner;

bool s3_phy_take(s3_phy_owner_t who)
{
    if (who == S3_PHY_FREE || (owner != S3_PHY_FREE && owner != who))
        return false;
    owner = who;
    return true;
}

void s3_phy_give(s3_phy_owner_t who)
{
    if (owner == who)
        owner = S3_PHY_FREE;
}

s3_phy_owner_t s3_phy_owner(void)
{
    return owner;
}
