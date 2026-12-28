// WorldColliderData.inc - generated: the World Collider rows of all skeleton families
namespace WcData {

    namespace CD = ::CapsuleDescriptor;
    namespace BS = ::BodyScale;

    inline constexpr int kFormatVersion  = 1;
    inline constexpr int kFamilyCount    = 10;
    inline constexpr int kNodeCount      = 25;
    inline constexpr int kRowTotal       = 497;
    inline constexpr int kMaxRowsPerBone = 9;

    enum class Frame : std::uint8_t {
        RT   = 0,

        NB   = 1,

        Node = 2,

    };

    enum RowFlag : std::uint8_t {
        kRescale     = 1u << 0,
        kBreastSize  = 1u << 1,
        kButtSize    = 1u << 2,
        kArmourShell = 1u << 3,
        kTipsOnShape = 1u << 4,
        kGrowShare   = 1u << 5,

    };

    struct Node {
        const char*   name;
        std::int8_t   slot;
        bool          left;
        std::int8_t   rideNode;
    };
    struct Bone {
        std::uint8_t  node;
        Frame         frame;
        std::uint16_t first;
        std::uint8_t  count;
    };
    struct Row {
        const char*   roleId;
        std::uint8_t  node;
        Frame         frame;
        char          side;
        CD::BodyPart  owner;
        std::uint8_t  flags;
        std::int8_t   region;
        std::uint8_t  bone;
        float         a[3];
        float         b[3];
        float         r;
    };
    struct FamilyData {
        CD::Family    id;
        const char*   key;
        const char*   srcMd5;
        std::uint8_t  dataPass;
        Frame         bodyFrame;
        bool          child;
        std::uint16_t rowCount;
        std::uint8_t  boneCount;
        std::uint8_t  bodyBoneCount;
        std::uint8_t  coreRows;
        std::uint8_t  limbRows;
        std::uint8_t  partOwned;
        std::uint8_t  breastRows;
        std::uint8_t  buttRows;
        std::uint8_t  tailRows;
        std::uint8_t  shlongRows;
        std::uint8_t  tipsRows;
        std::int8_t   boneOfSlot[12];
        std::int8_t   boneOfSlotL[12];
        const Bone*   bones;
        const Row*    rows;
    };

    inline constexpr Node kNodes[kNodeCount] = {
        { "NPC R Hand [RHnd]", 0, false, -1 },
        { "NPC R Forearm [RLar]", 1, false, -1 },
        { "NPC R UpperArm [RUar]", 2, false, -1 },
        { "NPC Head [Head]", 3, false, -1 },
        { "NPC Spine [Spn0]", 4, false, -1 },
        { "NPC Spine1 [Spn1]", 5, false, -1 },
        { "NPC Spine2 [Spn2]", 6, false, -1 },
        { "NPC Neck [Neck]", 7, false, -1 },
        { "NPC R Thigh [RThg]", 8, false, -1 },
        { "NPC R Calf [RClf]", 9, false, -1 },
        { "NPC R Foot [Rft ]", 10, false, -1 },
        { "NPC COM [COM ]", 11, false, -1 },
        { "NPC L Hand [LHnd]", 0, true, -1 },
        { "NPC L Forearm [LLar]", 1, true, -1 },
        { "NPC L UpperArm [LUar]", 2, true, -1 },
        { "NPC L Thigh [LThg]", 8, true, -1 },
        { "NPC L Calf [LClf]", 9, true, -1 },
        { "NPC L Foot [Lft ]", 10, true, -1 },
        { "NPC Genitals03 [Gen03]", -1, false, 3 },
        { "NPC GenitalsScrotum [GenScrot]", -1, false, 7 },
        { "TailBone01", -1, false, 10 },
        { "TailBone02", -1, false, 11 },
        { "TailBone03", -1, false, 12 },
        { "TailBone04", -1, false, 13 },
        { "TailBone05", -1, false, 14 },
    };

    inline constexpr Row kRows_HumanF[56] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.106120f, 1.613700f, 0.368190f }, { 3.094530f, -0.428650f, 7.806650f }, 1.989740f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 3.342560f, 0.828940f, -0.835620f }, { 5.441060f, -1.842130f, 5.361900f }, 1.808220f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 0.394880f, 1.015930f, 0.339280f }, { -0.631350f, -0.626860f, 7.136020f }, 1.808220f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.170020f, 2.453170f, -2.102430f }, { -1.094070f, 1.791220f, 7.006410f }, 3.160860f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.241590f, 1.872020f, 7.840920f }, { -0.643670f, 1.770300f, 15.301750f }, 2.590600f },

        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { 0.856200f, 0.542750f, -2.030180f }, { -0.124830f, 0.735930f, 6.477090f }, 3.682980f },
        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -0.078190f, -0.045360f, 4.210820f }, { -1.100430f, 0.968900f, 16.090840f }, 3.061810f },

        { "WcHeadPart2", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.004900f, 1.843820f, 6.021270f }, { 0.004350f, 0.799170f, 6.007410f }, 6.070540f },
        { "WcHeadPart1", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.007070f, 1.814920f, 8.183410f }, { 0.016310f, 0.770270f, 8.169540f }, 6.070530f },
        { "WcHeadPart3", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.018850f, 4.509820f, 8.193660f }, { -0.098990f, 4.514060f, 2.632270f }, 5.148410f },

        { "WcSpine0Part1", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { -0.000020f, 4.898430f, 14.889950f }, { -0.000020f, 4.426230f, 6.182670f }, 7.320950f },
        { "WcSpine0Part2R", 4, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape | kGrowShare, BS::kWaist, 4, { 3.608000f, 5.091370f, 14.524910f }, { 6.366430f, 3.175700f, 6.139750f }, 6.246690f },
        { "WcSpine0Part3L", 4, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape | kGrowShare, BS::kWaist, 4, { -3.608040f, 5.091360f, 14.524910f }, { -6.366450f, 3.175680f, 6.139760f }, 6.246690f },

        { "WcSpine1UpperL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -2.192690f, 6.544860f, 11.755170f }, { -1.807280f, 6.310850f, 9.581920f }, 6.567200f },
        { "WcSpine1LowerR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 2.192650f, 6.544870f, 11.755170f }, { 1.807240f, 6.310850f, 9.581920f }, 6.567200f },

        { "WcSpine2Part4R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 4.361170f, 1.088860f, 15.953360f }, { 3.304870f, 4.637400f, 8.395550f }, 7.065620f },
        { "WcSpine2Part5L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -4.361170f, 1.088830f, 15.953360f }, { -3.304890f, 4.637380f, 8.395550f }, 7.065620f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { 0.000000f, 1.047410f, 16.640860f }, { 0.000000f, 2.212940f, 14.418970f }, 7.423800f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.302260f, -0.050200f, 23.843760f }, { -10.282510f, -0.920690f, 18.703360f }, 4.416020f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.302280f, -0.050190f, 23.843760f }, { 10.282530f, -0.920630f, 18.703350f }, 4.416020f },
        { "WcBreastUpperR", 6, Frame::RT, 'R', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { 1.679030f, 1.546640f, 15.907480f }, { 4.535180f, 6.951070f, 10.408350f }, 5.982710f },
        { "WcBreastLowerR", 6, Frame::RT, 'R', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { 5.288530f, 9.098750f, 9.605580f }, { 4.087130f, 6.823200f, 9.047090f }, 5.361160f },
        { "WcBreastUpperL", 6, Frame::RT, 'L', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { -1.679030f, 1.546640f, 15.907480f }, { -4.535200f, 6.951050f, 10.408360f }, 5.982710f },
        { "WcBreastLowerL", 6, Frame::RT, 'L', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { -5.288570f, 9.098720f, 9.605590f }, { -4.087150f, 6.823180f, 9.047100f }, 5.361160f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, CD::kReshapeNone, 7, { -0.014960f, 0.439980f, 10.249040f }, { -0.017110f, 0.621260f, 0.034070f }, 4.006810f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale | kTipsOnShape, BS::kThighs, 8, { -0.006580f, -2.872040f, -5.898290f }, { -1.065890f, -0.418640f, 6.705070f }, 6.505150f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.235740f, 0.317100f, 14.520780f }, { 0.154550f, -0.667470f, 27.840610f }, 5.238220f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.492340f, -0.884910f, 6.784180f }, { -0.177980f, -0.157170f, 14.318470f }, 6.396060f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.413930f, -1.544060f, -0.189800f }, { -0.258970f, -1.326200f, 12.453220f }, 4.959550f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.205520f, -0.635510f, 14.267050f }, { 0.101910f, 0.053920f, 24.192730f }, 3.903970f },

        { "WcFootDownR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -1.071240f, -2.577040f, 0.353800f }, { -2.067330f, -10.122700f, -0.948830f }, 6.482830f },
        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -0.556430f, -1.750570f, 2.830120f }, { -0.335140f, -5.110590f, 9.779020f }, 6.482830f },

        { "WcCom", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 4.383310f, -2.460440f, 7.330800f }, { -4.383310f, -2.460440f, 7.330800f }, 7.360030f },
        { "WcButtR", 11, Frame::RT, 'R', CD::BodyPart::Butt, kRescale | kButtSize, CD::kReshapeNone, 11, { 2.979780f, -2.471110f, 9.036390f }, { 5.173330f, -6.418220f, 5.395750f }, 7.000140f },
        { "WcButtL", 11, Frame::RT, 'L', CD::BodyPart::Butt, kRescale | kButtSize, CD::kReshapeNone, 11, { -2.979780f, -2.471110f, 9.036390f }, { -5.173330f, -6.418220f, 5.395750f }, 7.000140f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.061060f, 1.667430f, 0.350420f }, { -3.070680f, -0.402780f, 7.778320f }, 1.989740f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -3.293710f, 0.886750f, -0.859920f }, { -5.409560f, -1.807920f, 5.321460f }, 1.808220f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.349550f, 1.070290f, 0.324330f }, { 0.657210f, -0.597370f, 7.117920f }, 1.808220f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.170680f, 2.414360f, -2.119640f }, { 1.132160f, 1.743150f, 6.988760f }, 3.160860f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.285060f, 1.820940f, 7.822590f }, { 0.723980f, 1.719050f, 15.286280f }, 2.590600f },

        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { -0.848460f, 0.551610f, -2.032970f }, { 0.126850f, 0.720910f, 6.475470f }, 3.682980f },
        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 0.070920f, -0.057110f, 4.208290f }, { 1.096230f, 0.928860f, 16.090430f }, 3.061810f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale | kTipsOnShape, BS::kThighs, 15, { 0.006580f, -2.872050f, -5.898290f }, { 1.065880f, -0.418620f, 6.705080f }, 6.505150f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.235750f, 0.317150f, 14.520770f }, { -0.154570f, -0.667390f, 27.840610f }, 5.238220f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.492330f, -0.884890f, 6.784180f }, { 0.177970f, -0.157120f, 14.318470f }, 6.396060f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.413850f, -1.544010f, -0.189650f }, { 0.259500f, -1.324900f, 12.453350f }, 4.959550f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.206170f, -0.634030f, 14.267110f }, { -0.100760f, 0.056400f, 24.192740f }, 3.903970f },

        { "WcFootDownL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 1.070940f, -2.577650f, 0.359250f }, { 2.066160f, -10.123400f, -0.943490f }, 6.482830f },
        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 0.555560f, -1.751220f, 2.835470f }, { 0.331750f, -5.111560f, 9.784130f }, 6.482830f },

        { "WcTailSeg1", 20, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 18, { 0.000000f, -2.821410f, 3.082080f }, { 0.000000f, -2.929810f, 11.697080f }, 4.601900f },

        { "WcTailSeg2", 21, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 19, { 0.000000f, -3.001610f, 2.553090f }, { 0.000000f, -3.135600f, 12.039090f }, 4.011200f },

        { "WcTailSeg3", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 20, { -0.000010f, -3.199190f, 2.211090f }, { -0.000010f, -3.246890f, 5.521090f }, 4.030400f },
        { "WcTailSeg4", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 20, { -0.000010f, -3.292980f, 8.729090f }, { -0.000010f, -3.355180f, 13.065090f }, 4.376200f },

        { "WcTailSeg5", 23, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 21, { -0.000010f, -3.389580f, 1.185090f }, { -0.000010f, -3.564070f, 13.725090f }, 3.239500f },

        { "WcTailSeg6", 24, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 22, { -0.000010f, -3.578970f, 0.525090f }, { -0.000010f, -3.754750f, 14.284090f }, 2.438400f },
        { "WcTailSeg7", 24, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 22, { -0.000010f, -3.769850f, 15.855090f }, { -0.000010f, -3.822840f, 19.804090f }, 1.714300f },
    };
    inline constexpr Bone kBones_HumanF[23] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 3 },
        { 4, Frame::RT, 10, 3 },
        { 5, Frame::RT, 13, 2 },
        { 6, Frame::RT, 15, 9 },
        { 7, Frame::RT, 24, 1 },
        { 8, Frame::RT, 25, 3 },
        { 9, Frame::RT, 28, 2 },
        { 10, Frame::RT, 30, 2 },
        { 11, Frame::RT, 32, 3 },
        { 12, Frame::RT, 35, 3 },
        { 13, Frame::RT, 38, 2 },
        { 14, Frame::RT, 40, 2 },
        { 15, Frame::RT, 42, 3 },
        { 16, Frame::RT, 45, 2 },
        { 17, Frame::RT, 47, 2 },
        { 20, Frame::Node, 49, 1 },
        { 21, Frame::Node, 50, 1 },
        { 22, Frame::Node, 51, 2 },
        { 23, Frame::Node, 53, 1 },
        { 24, Frame::Node, 54, 2 },
    };

    inline constexpr Row kRows_ErinF[49] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.106120f, 1.613700f, 0.368190f }, { 3.094530f, -0.428650f, 7.806650f }, 1.989740f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 3.342560f, 0.828940f, -0.835620f }, { 5.441060f, -1.842130f, 5.361900f }, 1.808220f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 0.394880f, 1.015930f, 0.339280f }, { -0.631350f, -0.626860f, 7.136020f }, 1.808220f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.170020f, 2.453170f, -2.102430f }, { -1.094070f, 1.791220f, 7.006410f }, 3.160860f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.241590f, 1.872020f, 7.840920f }, { -0.643670f, 1.770300f, 15.301750f }, 2.590600f },

        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { 0.856200f, 0.542750f, -2.030180f }, { -0.124830f, 0.735930f, 6.477090f }, 3.682980f },
        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -0.078190f, -0.045360f, 4.210820f }, { -1.100430f, 0.968900f, 16.090840f }, 3.061810f },

        { "WcHeadPart1", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.010130f, 2.002830f, 8.429070f }, { -0.000530f, 0.917200f, 8.414660f }, 6.308660f },
        { "WcHeadPart2", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.008960f, 1.618330f, 6.033830f }, { -0.000410f, 0.651800f, 6.021000f }, 5.616590f },
        { "WcHeadPart3", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.006260f, 3.932500f, 8.813200f }, { -0.075090f, 3.936810f, 3.168770f }, 5.225280f },

        { "WcSpine0Part1", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { -0.000020f, 4.898430f, 14.889950f }, { -0.000020f, 4.426230f, 6.182670f }, 7.320950f },
        { "WcSpine0Part2R", 4, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape | kGrowShare, BS::kWaist, 4, { 3.608000f, 5.091370f, 14.524910f }, { 6.366430f, 3.175700f, 6.139750f }, 6.246690f },
        { "WcSpine0Part3L", 4, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape | kGrowShare, BS::kWaist, 4, { -3.608040f, 5.091360f, 14.524910f }, { -6.366450f, 3.175680f, 6.139760f }, 6.246690f },

        { "WcSpine1UpperL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -2.192690f, 6.544860f, 11.755170f }, { -1.807280f, 6.310850f, 9.581920f }, 6.567200f },
        { "WcSpine1LowerR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 2.192650f, 6.544870f, 11.755170f }, { 1.807240f, 6.310850f, 9.581920f }, 6.567200f },

        { "WcSpine2Part4R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 4.361170f, 1.088860f, 15.953360f }, { 3.304870f, 4.637400f, 8.395550f }, 7.065620f },
        { "WcSpine2Part5L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -4.361170f, 1.088830f, 15.953360f }, { -3.304890f, 4.637380f, 8.395550f }, 7.065620f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { 0.000000f, 1.047410f, 16.640860f }, { 0.000000f, 2.212940f, 14.418970f }, 7.423800f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.302260f, -0.050200f, 23.843760f }, { -10.282510f, -0.920690f, 18.703360f }, 4.416020f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.302280f, -0.050190f, 23.843760f }, { 10.282530f, -0.920630f, 18.703350f }, 4.416020f },
        { "WcBreastUpperR", 6, Frame::RT, 'R', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { 1.679030f, 1.546640f, 15.907480f }, { 4.535180f, 6.951070f, 10.408350f }, 5.982710f },
        { "WcBreastLowerR", 6, Frame::RT, 'R', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { 5.288530f, 9.098750f, 9.605580f }, { 4.087130f, 6.823200f, 9.047090f }, 5.361160f },
        { "WcBreastUpperL", 6, Frame::RT, 'L', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { -1.679030f, 1.546640f, 15.907480f }, { -4.535200f, 6.951050f, 10.408360f }, 5.982710f },
        { "WcBreastLowerL", 6, Frame::RT, 'L', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { -5.288570f, 9.098720f, 9.605590f }, { -4.087150f, 6.823180f, 9.047100f }, 5.361160f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, CD::kReshapeNone, 7, { -0.014960f, 0.439980f, 10.249040f }, { -0.017110f, 0.621260f, 0.034070f }, 4.006810f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale | kTipsOnShape, BS::kThighs, 8, { -0.006580f, -2.872040f, -5.898290f }, { -1.065890f, -0.418640f, 6.705070f }, 6.505150f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.235740f, 0.317100f, 14.520780f }, { 0.154550f, -0.667470f, 27.840610f }, 5.238220f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.492340f, -0.884910f, 6.784180f }, { -0.177980f, -0.157170f, 14.318470f }, 6.396060f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.413930f, -1.544060f, -0.189800f }, { -0.258970f, -1.326200f, 12.453220f }, 4.959550f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.205520f, -0.635510f, 14.267050f }, { 0.101910f, 0.053920f, 24.192730f }, 3.903970f },

        { "WcFootDownR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -1.071240f, -2.577040f, 0.353800f }, { -2.067330f, -10.122700f, -0.948830f }, 6.482830f },
        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -0.556430f, -1.750570f, 2.830120f }, { -0.335140f, -5.110590f, 9.779020f }, 6.482830f },

        { "WcCom", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 4.383310f, -2.460440f, 7.330800f }, { -4.383310f, -2.460440f, 7.330800f }, 7.360030f },
        { "WcButtR", 11, Frame::RT, 'R', CD::BodyPart::Butt, kRescale | kButtSize, CD::kReshapeNone, 11, { 2.979780f, -2.471110f, 9.036390f }, { 5.173330f, -6.418220f, 5.395750f }, 7.000140f },
        { "WcButtL", 11, Frame::RT, 'L', CD::BodyPart::Butt, kRescale | kButtSize, CD::kReshapeNone, 11, { -2.979780f, -2.471110f, 9.036390f }, { -5.173330f, -6.418220f, 5.395750f }, 7.000140f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.061060f, 1.667430f, 0.350420f }, { -3.070680f, -0.402780f, 7.778320f }, 1.989740f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -3.293710f, 0.886750f, -0.859920f }, { -5.409560f, -1.807920f, 5.321460f }, 1.808220f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.349550f, 1.070290f, 0.324330f }, { 0.657210f, -0.597370f, 7.117920f }, 1.808220f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.170680f, 2.414360f, -2.119640f }, { 1.132160f, 1.743150f, 6.988760f }, 3.160860f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.285060f, 1.820940f, 7.822590f }, { 0.723980f, 1.719050f, 15.286280f }, 2.590600f },

        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { -0.848460f, 0.551610f, -2.032970f }, { 0.126850f, 0.720910f, 6.475470f }, 3.682980f },
        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 0.070920f, -0.057110f, 4.208290f }, { 1.096230f, 0.928860f, 16.090430f }, 3.061810f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale | kTipsOnShape, BS::kThighs, 15, { 0.006580f, -2.872050f, -5.898290f }, { 1.065880f, -0.418620f, 6.705080f }, 6.505150f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.235750f, 0.317150f, 14.520770f }, { -0.154570f, -0.667390f, 27.840610f }, 5.238220f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.492330f, -0.884890f, 6.784180f }, { 0.177970f, -0.157120f, 14.318470f }, 6.396060f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.413850f, -1.544010f, -0.189650f }, { 0.259500f, -1.324900f, 12.453350f }, 4.959550f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.206170f, -0.634030f, 14.267110f }, { -0.100760f, 0.056400f, 24.192740f }, 3.903970f },

        { "WcFootDownL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 1.070940f, -2.577650f, 0.359250f }, { 2.066160f, -10.123400f, -0.943490f }, 6.482830f },
        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 0.555560f, -1.751220f, 2.835470f }, { 0.331750f, -5.111560f, 9.784130f }, 6.482830f },
    };
    inline constexpr Bone kBones_ErinF[18] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 3 },
        { 4, Frame::RT, 10, 3 },
        { 5, Frame::RT, 13, 2 },
        { 6, Frame::RT, 15, 9 },
        { 7, Frame::RT, 24, 1 },
        { 8, Frame::RT, 25, 3 },
        { 9, Frame::RT, 28, 2 },
        { 10, Frame::RT, 30, 2 },
        { 11, Frame::RT, 32, 3 },
        { 12, Frame::RT, 35, 3 },
        { 13, Frame::RT, 38, 2 },
        { 14, Frame::RT, 40, 2 },
        { 15, Frame::RT, 42, 3 },
        { 16, Frame::RT, 45, 2 },
        { 17, Frame::RT, 47, 2 },
    };

    inline constexpr Row kRows_ArgonianF[56] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.106120f, 1.613700f, 0.368190f }, { 3.094530f, -0.428650f, 7.806650f }, 1.989740f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 3.342560f, 0.828940f, -0.835620f }, { 5.441060f, -1.842130f, 5.361900f }, 1.808220f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 0.394880f, 1.015930f, 0.339280f }, { -0.631350f, -0.626860f, 7.136020f }, 1.808220f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.170020f, 2.453170f, -2.102430f }, { -1.094070f, 1.791220f, 7.006410f }, 3.160860f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.241590f, 1.872020f, 7.840920f }, { -0.643670f, 1.770300f, 15.301750f }, 2.590600f },

        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { 0.856200f, 0.542750f, -2.030180f }, { -0.124830f, 0.735930f, 6.477090f }, 3.682980f },
        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -0.078190f, -0.045360f, 4.210820f }, { -1.100430f, 0.968900f, 16.090840f }, 3.061810f },

        { "WcHeadPart1", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.029920f, 5.450900f, 8.421720f }, { 0.009370f, 1.345720f, 8.385960f }, 5.888080f },
        { "WcHeadPart3", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.019560f, 3.132070f, 5.218850f }, { -0.010650f, 2.124890f, 5.205490f }, 5.852830f },
        { "WcHeadPart2", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.027810f, 5.540430f, 9.210650f }, { -0.152170f, 9.755110f, 5.399140f }, 5.261270f },

        { "WcSpine0Part1", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { -0.000020f, 4.898430f, 14.889950f }, { -0.000020f, 4.426230f, 6.182670f }, 7.320950f },
        { "WcSpine0Part2R", 4, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape | kGrowShare, BS::kWaist, 4, { 3.608000f, 5.091370f, 14.524910f }, { 6.366430f, 3.175700f, 6.139750f }, 6.246690f },
        { "WcSpine0Part3L", 4, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape | kGrowShare, BS::kWaist, 4, { -3.608040f, 5.091360f, 14.524910f }, { -6.366450f, 3.175680f, 6.139760f }, 6.246690f },

        { "WcSpine1UpperL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -2.192690f, 6.544860f, 11.755170f }, { -1.807280f, 6.310850f, 9.581920f }, 6.567200f },
        { "WcSpine1LowerR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 2.192650f, 6.544870f, 11.755170f }, { 1.807240f, 6.310850f, 9.581920f }, 6.567200f },

        { "WcSpine2Part4R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 4.361170f, 1.088860f, 15.953360f }, { 3.304870f, 4.637400f, 8.395550f }, 7.065620f },
        { "WcSpine2Part5L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -4.361170f, 1.088830f, 15.953360f }, { -3.304890f, 4.637380f, 8.395550f }, 7.065620f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { 0.000000f, 1.047410f, 16.640860f }, { 0.000000f, 2.212940f, 14.418970f }, 7.423800f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.302260f, -0.050200f, 23.843760f }, { -10.282510f, -0.920690f, 18.703360f }, 4.416020f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.302280f, -0.050190f, 23.843760f }, { 10.282530f, -0.920630f, 18.703350f }, 4.416020f },
        { "WcBreastUpperR", 6, Frame::RT, 'R', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { 1.679030f, 1.546640f, 15.907480f }, { 4.535180f, 6.951070f, 10.408350f }, 5.982710f },
        { "WcBreastLowerR", 6, Frame::RT, 'R', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { 5.288530f, 9.098750f, 9.605580f }, { 4.087130f, 6.823200f, 9.047090f }, 5.361160f },
        { "WcBreastUpperL", 6, Frame::RT, 'L', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { -1.679030f, 1.546640f, 15.907480f }, { -4.535200f, 6.951050f, 10.408360f }, 5.982710f },
        { "WcBreastLowerL", 6, Frame::RT, 'L', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { -5.288570f, 9.098720f, 9.605590f }, { -4.087150f, 6.823180f, 9.047100f }, 5.361160f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, CD::kReshapeNone, 7, { -0.028080f, 1.696400f, 11.509090f }, { -0.013460f, 0.293000f, 0.837740f }, 4.221220f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale | kTipsOnShape, BS::kThighs, 8, { -0.006580f, -2.872040f, -5.898290f }, { -1.065890f, -0.418640f, 6.705070f }, 6.505150f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.235740f, 0.317100f, 14.520780f }, { 0.154550f, -0.667470f, 27.840610f }, 5.238220f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.492340f, -0.884910f, 6.784180f }, { -0.177980f, -0.157170f, 14.318470f }, 6.396060f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.413930f, -1.544060f, -0.189800f }, { -0.258970f, -1.326200f, 12.453220f }, 4.959550f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.205520f, -0.635510f, 14.267050f }, { 0.101910f, 0.053920f, 24.192730f }, 3.903970f },

        { "WcFootDownR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -1.071240f, -2.577040f, 0.353800f }, { -2.067330f, -10.122700f, -0.948830f }, 6.482830f },
        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -0.556430f, -1.750570f, 2.830120f }, { -0.335140f, -5.110590f, 9.779020f }, 6.482830f },

        { "WcCom", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 4.383310f, -2.460440f, 7.330800f }, { -4.383310f, -2.460440f, 7.330800f }, 7.360030f },
        { "WcButtR", 11, Frame::RT, 'R', CD::BodyPart::Butt, kRescale | kButtSize, CD::kReshapeNone, 11, { 2.979780f, -2.471110f, 9.036390f }, { 5.173330f, -6.418220f, 5.395750f }, 7.000140f },
        { "WcButtL", 11, Frame::RT, 'L', CD::BodyPart::Butt, kRescale | kButtSize, CD::kReshapeNone, 11, { -2.979780f, -2.471110f, 9.036390f }, { -5.173330f, -6.418220f, 5.395750f }, 7.000140f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.061060f, 1.667430f, 0.350420f }, { -3.070680f, -0.402780f, 7.778320f }, 1.989740f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -3.293710f, 0.886750f, -0.859920f }, { -5.409560f, -1.807920f, 5.321460f }, 1.808220f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.349550f, 1.070290f, 0.324330f }, { 0.657210f, -0.597370f, 7.117920f }, 1.808220f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.170680f, 2.414360f, -2.119640f }, { 1.132160f, 1.743150f, 6.988760f }, 3.160860f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.285060f, 1.820940f, 7.822590f }, { 0.723980f, 1.719050f, 15.286280f }, 2.590600f },

        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { -0.848460f, 0.551610f, -2.032970f }, { 0.126850f, 0.720910f, 6.475470f }, 3.682980f },
        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 0.070920f, -0.057110f, 4.208290f }, { 1.096230f, 0.928860f, 16.090430f }, 3.061810f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale | kTipsOnShape, BS::kThighs, 15, { 0.006580f, -2.872050f, -5.898290f }, { 1.065880f, -0.418620f, 6.705080f }, 6.505150f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.235750f, 0.317150f, 14.520770f }, { -0.154570f, -0.667390f, 27.840610f }, 5.238220f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.492330f, -0.884890f, 6.784180f }, { 0.177970f, -0.157120f, 14.318470f }, 6.396060f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.413850f, -1.544010f, -0.189650f }, { 0.259500f, -1.324900f, 12.453350f }, 4.959550f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.206170f, -0.634030f, 14.267110f }, { -0.100760f, 0.056400f, 24.192740f }, 3.903970f },

        { "WcFootDownL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 1.070940f, -2.577650f, 0.359250f }, { 2.066160f, -10.123400f, -0.943490f }, 6.482830f },
        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 0.555560f, -1.751220f, 2.835470f }, { 0.331750f, -5.111560f, 9.784130f }, 6.482830f },

        { "WcTailSeg1", 20, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 18, { -0.000100f, -2.709810f, 3.082080f }, { -0.000500f, -2.801510f, 11.697080f }, 4.241400f },

        { "WcTailSeg2", 21, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 19, { -0.000400f, -2.533310f, 2.553080f }, { -0.000300f, -1.852300f, 12.039080f }, 3.776900f },

        { "WcTailSeg3", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 20, { -0.000300f, -1.483290f, 2.211090f }, { -0.000300f, -2.381390f, 5.521090f }, 3.732100f },
        { "WcTailSeg4", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 20, { -0.000300f, -1.846980f, 8.729090f }, { -0.000210f, -2.354980f, 13.065090f }, 4.120600f },

        { "WcTailSeg5", 23, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 21, { -0.000210f, -2.098280f, 1.185090f }, { -0.000210f, -2.031070f, 13.725090f }, 3.355200f },

        { "WcTailSeg6", 24, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 22, { -0.000210f, -2.163370f, 0.525090f }, { -0.000310f, -2.745950f, 14.284090f }, 2.807000f },
        { "WcTailSeg7", 24, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 22, { -0.000310f, -2.728350f, 15.855090f }, { -0.000310f, -2.762740f, 19.804090f }, 1.842400f },
    };
    inline constexpr Bone kBones_ArgonianF[23] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 3 },
        { 4, Frame::RT, 10, 3 },
        { 5, Frame::RT, 13, 2 },
        { 6, Frame::RT, 15, 9 },
        { 7, Frame::RT, 24, 1 },
        { 8, Frame::RT, 25, 3 },
        { 9, Frame::RT, 28, 2 },
        { 10, Frame::RT, 30, 2 },
        { 11, Frame::RT, 32, 3 },
        { 12, Frame::RT, 35, 3 },
        { 13, Frame::RT, 38, 2 },
        { 14, Frame::RT, 40, 2 },
        { 15, Frame::RT, 42, 3 },
        { 16, Frame::RT, 45, 2 },
        { 17, Frame::RT, 47, 2 },
        { 20, Frame::Node, 49, 1 },
        { 21, Frame::Node, 50, 1 },
        { 22, Frame::Node, 51, 2 },
        { 23, Frame::Node, 53, 1 },
        { 24, Frame::Node, 54, 2 },
    };

    inline constexpr Row kRows_KhajiitF[54] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.106120f, 1.613700f, 0.368190f }, { 3.094530f, -0.428650f, 7.806650f }, 1.989740f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 3.342560f, 0.828940f, -0.835620f }, { 5.441060f, -1.842130f, 5.361900f }, 1.808220f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 0.394880f, 1.015930f, 0.339280f }, { -0.631350f, -0.626860f, 7.136020f }, 1.808220f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.170020f, 2.453170f, -2.102430f }, { -1.094070f, 1.791220f, 7.006410f }, 3.160860f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.241590f, 1.872020f, 7.840920f }, { -0.643670f, 1.770300f, 15.301750f }, 2.590600f },

        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { 0.856200f, 0.542750f, -2.030180f }, { -0.124830f, 0.735930f, 6.477090f }, 3.682980f },
        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -0.078190f, -0.045360f, 4.210820f }, { -1.100430f, 0.968900f, 16.090840f }, 3.061810f },

        { "WcHeadUpper", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.014580f, 3.027310f, 8.341970f }, { 0.017000f, 2.491990f, 5.659670f }, 6.935870f },
        { "WcHeadLower", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.039710f, 5.407870f, 7.575040f }, { -0.029190f, 6.739540f, 5.385560f }, 6.497960f },

        { "WcSpine0Part1", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { -0.000020f, 4.898430f, 14.889950f }, { -0.000020f, 4.426230f, 6.182670f }, 7.320950f },
        { "WcSpine0Part2R", 4, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape | kGrowShare, BS::kWaist, 4, { 3.608000f, 5.091370f, 14.524910f }, { 6.366430f, 3.175700f, 6.139750f }, 6.246690f },
        { "WcSpine0Part3L", 4, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape | kGrowShare, BS::kWaist, 4, { -3.608040f, 5.091360f, 14.524910f }, { -6.366450f, 3.175680f, 6.139760f }, 6.246690f },

        { "WcSpine1UpperL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -2.192690f, 6.544860f, 11.755170f }, { -1.807280f, 6.310850f, 9.581920f }, 6.567200f },
        { "WcSpine1LowerR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 2.192650f, 6.544870f, 11.755170f }, { 1.807240f, 6.310850f, 9.581920f }, 6.567200f },

        { "WcSpine2Part4R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 4.361170f, 1.088860f, 15.953360f }, { 3.304870f, 4.637400f, 8.395550f }, 7.065620f },
        { "WcSpine2Part5L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -4.361170f, 1.088830f, 15.953360f }, { -3.304890f, 4.637380f, 8.395550f }, 7.065620f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { 0.000000f, 1.047410f, 16.640860f }, { 0.000000f, 2.212940f, 14.418970f }, 7.423800f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.302260f, -0.050200f, 23.843760f }, { -10.282510f, -0.920690f, 18.703360f }, 4.416020f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.302280f, -0.050190f, 23.843760f }, { 10.282530f, -0.920630f, 18.703350f }, 4.416020f },
        { "WcBreastUpperR", 6, Frame::RT, 'R', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { 1.679030f, 1.546640f, 15.907480f }, { 4.535180f, 6.951070f, 10.408350f }, 5.982710f },
        { "WcBreastLowerR", 6, Frame::RT, 'R', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { 5.288530f, 9.098750f, 9.605580f }, { 4.087130f, 6.823200f, 9.047090f }, 5.361160f },
        { "WcBreastUpperL", 6, Frame::RT, 'L', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { -1.679030f, 1.546640f, 15.907480f }, { -4.535200f, 6.951050f, 10.408360f }, 5.982710f },
        { "WcBreastLowerL", 6, Frame::RT, 'L', CD::BodyPart::Breast, kRescale | kBreastSize, CD::kReshapeNone, 6, { -5.288570f, 9.098720f, 9.605590f }, { -4.087150f, 6.823180f, 9.047100f }, 5.361160f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, CD::kReshapeNone, 7, { 0.043300f, 1.193140f, 9.886100f }, { 0.053720f, 0.195380f, 3.132960f }, 4.610960f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale | kTipsOnShape, BS::kThighs, 8, { -0.006580f, -2.872040f, -5.898290f }, { -1.065890f, -0.418640f, 6.705070f }, 6.505150f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.235740f, 0.317100f, 14.520780f }, { 0.154550f, -0.667470f, 27.840610f }, 5.238220f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.492340f, -0.884910f, 6.784180f }, { -0.177980f, -0.157170f, 14.318470f }, 6.396060f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.413930f, -1.544060f, -0.189800f }, { -0.258970f, -1.326200f, 12.453220f }, 4.959550f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.205520f, -0.635510f, 14.267050f }, { 0.101910f, 0.053920f, 24.192730f }, 3.903970f },

        { "WcFootDownR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -1.071240f, -2.577040f, 0.353800f }, { -2.067330f, -10.122700f, -0.948830f }, 6.482830f },
        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -0.556430f, -1.750570f, 2.830120f }, { -0.335140f, -5.110590f, 9.779020f }, 6.482830f },

        { "WcCom", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 4.383310f, -2.460440f, 7.330800f }, { -4.383310f, -2.460440f, 7.330800f }, 7.360030f },
        { "WcButtR", 11, Frame::RT, 'R', CD::BodyPart::Butt, kRescale | kButtSize, CD::kReshapeNone, 11, { 2.979780f, -2.471110f, 9.036390f }, { 5.173330f, -6.418220f, 5.395750f }, 7.000140f },
        { "WcButtL", 11, Frame::RT, 'L', CD::BodyPart::Butt, kRescale | kButtSize, CD::kReshapeNone, 11, { -2.979780f, -2.471110f, 9.036390f }, { -5.173330f, -6.418220f, 5.395750f }, 7.000140f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.061060f, 1.667430f, 0.350420f }, { -3.070680f, -0.402780f, 7.778320f }, 1.989740f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -3.293710f, 0.886750f, -0.859920f }, { -5.409560f, -1.807920f, 5.321460f }, 1.808220f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.349550f, 1.070290f, 0.324330f }, { 0.657210f, -0.597370f, 7.117920f }, 1.808220f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.170680f, 2.414360f, -2.119640f }, { 1.132160f, 1.743150f, 6.988760f }, 3.160860f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.285060f, 1.820940f, 7.822590f }, { 0.723980f, 1.719050f, 15.286280f }, 2.590600f },

        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { -0.848460f, 0.551610f, -2.032970f }, { 0.126850f, 0.720910f, 6.475470f }, 3.682980f },
        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 0.070920f, -0.057110f, 4.208290f }, { 1.096230f, 0.928860f, 16.090430f }, 3.061810f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale | kTipsOnShape, BS::kThighs, 15, { 0.006580f, -2.872050f, -5.898290f }, { 1.065880f, -0.418620f, 6.705080f }, 6.505150f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.235750f, 0.317150f, 14.520770f }, { -0.154570f, -0.667390f, 27.840610f }, 5.238220f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.492330f, -0.884890f, 6.784180f }, { 0.177970f, -0.157120f, 14.318470f }, 6.396060f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.413850f, -1.544010f, -0.189650f }, { 0.259500f, -1.324900f, 12.453350f }, 4.959550f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.206170f, -0.634030f, 14.267110f }, { -0.100760f, 0.056400f, 24.192740f }, 3.903970f },

        { "WcFootDownL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 1.070940f, -2.577650f, 0.359250f }, { 2.066160f, -10.123400f, -0.943490f }, 6.482830f },
        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 0.555560f, -1.751220f, 2.835470f }, { 0.331750f, -5.111560f, 9.784130f }, 6.482830f },

        { "WcTailSeg1", 20, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 18, { 0.000300f, 0.308090f, 1.982080f }, { 0.007400f, -0.508610f, 12.529080f }, 3.731100f },

        { "WcTailSeg2", 21, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 19, { 0.009200f, -1.095410f, 1.721080f }, { -0.004500f, -1.991400f, 12.537080f }, 3.515000f },

        { "WcTailSeg3", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 20, { 0.005200f, -1.970990f, 1.713090f }, { 0.011200f, -2.032790f, 5.465090f }, 3.504400f },
        { "WcTailSeg4", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 20, { 0.010300f, -2.034780f, 8.785090f }, { 0.007090f, -2.079280f, 12.258090f }, 3.490200f },

        { "WcTailSeg5", 23, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 21, { 0.008790f, -2.076480f, 1.992090f }, { 0.004490f, -1.718870f, 11.788090f }, 3.523500f },

        { "WcTailSeg6", 24, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 22, { 0.004490f, -1.675460f, 2.462090f }, { -0.010610f, -1.338550f, 15.403090f }, 4.023200f },
    };
    inline constexpr Bone kBones_KhajiitF[23] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 2 },
        { 4, Frame::RT, 9, 3 },
        { 5, Frame::RT, 12, 2 },
        { 6, Frame::RT, 14, 9 },
        { 7, Frame::RT, 23, 1 },
        { 8, Frame::RT, 24, 3 },
        { 9, Frame::RT, 27, 2 },
        { 10, Frame::RT, 29, 2 },
        { 11, Frame::RT, 31, 3 },
        { 12, Frame::RT, 34, 3 },
        { 13, Frame::RT, 37, 2 },
        { 14, Frame::RT, 39, 2 },
        { 15, Frame::RT, 41, 3 },
        { 16, Frame::RT, 44, 2 },
        { 17, Frame::RT, 46, 2 },
        { 20, Frame::Node, 48, 1 },
        { 21, Frame::Node, 49, 1 },
        { 22, Frame::Node, 50, 2 },
        { 23, Frame::Node, 52, 1 },
        { 24, Frame::Node, 53, 1 },
    };

    inline constexpr Row kRows_HumanM[46] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.113430f, 1.086570f, 0.644560f }, { 2.365110f, -0.029310f, 8.336770f }, 1.989730f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.938870f, 0.839840f, -0.276850f }, { 5.537490f, -0.663260f, 6.121240f }, 1.808220f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 0.502000f, 0.411850f, -0.354760f }, { -0.776790f, -0.545640f, 6.529680f }, 1.808220f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.924650f, 2.233280f, -1.850590f }, { -1.366730f, 1.909200f, 7.747950f }, 3.329410f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.816220f, 1.727280f, 5.533580f }, { -0.715230f, 1.914070f, 14.034730f }, 2.967400f },

        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -0.813870f, 0.382370f, -3.351800f }, { -0.914620f, 0.418010f, 5.986240f }, 4.015270f },
        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -1.012840f, 0.413350f, 2.403810f }, { -1.584480f, 1.065840f, 15.390910f }, 3.330220f },

        { "WcHeadPart3", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.010150f, 4.382120f, 8.415080f }, { -0.016890f, 4.387380f, 2.594350f }, 5.387940f },
        { "WcHeadPart1", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.016780f, 1.874580f, 8.533870f }, { 0.027730f, 0.829860f, 8.533090f }, 6.070520f },
        { "WcHeadPart2", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.014340f, 1.876560f, 6.371590f }, { 0.025280f, 0.831840f, 6.370810f }, 6.070530f },

        { "WcSpine0Lower", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { -0.005410f, 4.649660f, 13.035200f }, { -0.005310f, 4.540300f, 3.668610f }, 7.864280f },
        { "WcSpine0Upper", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kWaist, 4, { -0.000110f, 4.707690f, 11.738770f }, { -0.000100f, 4.183320f, 9.274720f }, 8.728960f },

        { "WcSpine1LowerL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -3.214890f, 6.453080f, 12.093630f }, { -2.795920f, 6.198710f, 9.731420f }, 7.138250f },
        { "WcSpine1UpperR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 3.203960f, 6.453000f, 12.093650f }, { 2.785060f, 6.198640f, 9.731440f }, 7.138250f },

        { "WcSpine2Part5R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 5.776320f, 0.242960f, 16.767950f }, { 2.970300f, 3.263330f, 7.627240f }, 8.418500f },
        { "WcSpine2Part6", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 3.720380f, 6.522310f, 12.095750f }, { -3.694380f, 6.522160f, 12.095640f }, 6.225060f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { -0.005240f, 0.778850f, 17.065870f }, { -0.005200f, 2.167350f, 14.418900f }, 8.844080f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.624970f, -0.705740f, 25.480430f }, { -11.916570f, -1.588570f, 18.112060f }, 5.299220f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.625210f, -0.705810f, 25.480610f }, { 11.916810f, -1.588580f, 18.112240f }, 5.299220f },
        { "WcSpine2Part4L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -5.776250f, 0.242930f, 16.767970f }, { -2.970280f, 3.263300f, 7.627280f }, 8.418500f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, CD::kReshapeNone, 7, { -0.011360f, 0.088230f, 11.735410f }, { -0.014330f, 0.338910f, -2.388560f }, 5.540120f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.948180f, -1.569220f, -6.937540f }, { -0.792780f, 0.250990f, 9.737660f }, 6.614000f },
        { "WcThighPart1R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 1.708440f, -5.286180f, -3.433380f }, { 0.047480f, -2.048100f, 3.279030f }, 6.410370f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.506420f, 0.911400f, 14.862570f }, { -0.327510f, 0.228700f, 27.375290f }, 4.915140f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.689470f, 0.066710f, 11.175230f }, { -0.767600f, 0.051900f, 18.470960f }, 6.125510f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.239610f, -0.903140f, -0.734700f }, { -0.524090f, -2.162860f, 11.845010f }, 4.959540f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.233490f, -0.792420f, 14.056980f }, { 0.073660f, -0.102260f, 23.982610f }, 3.903970f },

        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { 0.542040f, -2.134520f, 3.230760f }, { 0.507600f, -2.886650f, 10.915730f }, 6.482820f },

        { "WcComUpper", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 4.214840f, -2.462560f, 6.540870f }, { -4.114160f, -2.551500f, 6.651710f }, 6.993630f },
        { "WcComLower", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 3.147640f, 1.334650f, 1.841520f }, { -3.047380f, 1.268490f, 1.923960f }, 5.201780f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.069030f, 1.139260f, 0.624840f }, { -2.342960f, -0.005210f, 8.312090f }, 1.989730f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.891670f, 0.895700f, -0.299890f }, { -5.508620f, -0.631920f, 6.084900f }, 1.808220f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.454450f, 0.468740f, -0.372220f }, { 0.804400f, -0.513870f, 6.512340f }, 1.808220f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.923450f, 2.183700f, -1.871900f }, { 1.410200f, 1.856480f, 7.729030f }, 3.329410f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.845780f, 1.670850f, 5.512190f }, { 0.791010f, 1.863250f, 14.019070f }, 2.967400f },

        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 0.820360f, 0.368010f, -3.353110f }, { 0.912330f, 0.391900f, 5.985060f }, 4.015270f },
        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 1.014040f, 0.389710f, 2.402720f }, { 1.582340f, 1.019410f, 15.391090f }, 3.330220f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.948160f, -1.569230f, -6.937560f }, { 0.792650f, 0.250880f, 9.737670f }, 6.614000f },
        { "WcThighPart1L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -1.708450f, -5.286210f, -3.433430f }, { -0.047550f, -2.048170f, 3.279020f }, 6.410370f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.506240f, 0.911250f, 14.862570f }, { 0.327210f, 0.228480f, 27.375290f }, 4.915140f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.689320f, 0.066590f, 11.175230f }, { 0.767390f, 0.051730f, 18.470970f }, 6.125510f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.239240f, -0.903470f, -0.734690f }, { 0.523880f, -2.162830f, 11.845050f }, 4.959540f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.233390f, -0.792310f, 14.056980f }, { -0.073550f, -0.101850f, 23.982600f }, 3.903970f },

        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { -0.543650f, -2.134990f, 3.233300f }, { -0.511500f, -2.887530f, 10.918240f }, 6.482820f },

        { "WcShlongPart2", 18, Frame::Node, 'C', CD::BodyPart::Shlong, kRescale, CD::kReshapeNone, 18, { -0.040570f, 4.207720f, 0.080340f }, { -0.061130f, -2.763770f, 0.124420f }, 1.595670f },

        { "WcShlongPart1", 19, Frame::Node, 'C', CD::BodyPart::Shlong, kRescale, CD::kReshapeNone, 19, { -1.089540f, 0.736620f, -0.166910f }, { 0.910090f, 0.711180f, -0.411860f }, 1.691470f },
    };
    inline constexpr Bone kBones_HumanM[20] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 3 },
        { 4, Frame::RT, 10, 2 },
        { 5, Frame::RT, 12, 2 },
        { 6, Frame::RT, 14, 6 },
        { 7, Frame::RT, 20, 1 },
        { 8, Frame::RT, 21, 4 },
        { 9, Frame::RT, 25, 2 },
        { 10, Frame::RT, 27, 1 },
        { 11, Frame::RT, 28, 2 },
        { 12, Frame::RT, 30, 3 },
        { 13, Frame::RT, 33, 2 },
        { 14, Frame::RT, 35, 2 },
        { 15, Frame::RT, 37, 4 },
        { 16, Frame::RT, 41, 2 },
        { 17, Frame::RT, 43, 1 },
        { 18, Frame::Node, 44, 1 },
        { 19, Frame::Node, 45, 1 },
    };

    inline constexpr Row kRows_ArgonianM[53] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.113430f, 1.086570f, 0.644560f }, { 2.365110f, -0.029310f, 8.336770f }, 1.989730f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.938870f, 0.839840f, -0.276850f }, { 5.537490f, -0.663260f, 6.121240f }, 1.808220f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 0.502000f, 0.411850f, -0.354760f }, { -0.776790f, -0.545640f, 6.529680f }, 1.808220f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.924650f, 2.233280f, -1.850590f }, { -1.366730f, 1.909200f, 7.747950f }, 3.329410f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.816220f, 1.727280f, 5.533580f }, { -0.715230f, 1.914070f, 14.034730f }, 2.967400f },

        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -0.813870f, 0.382370f, -3.351800f }, { -0.914620f, 0.418010f, 5.986240f }, 4.015270f },
        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -1.012840f, 0.413350f, 2.403810f }, { -1.584480f, 1.065840f, 15.390910f }, 3.330220f },

        { "WcHeadPart1", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.030940f, 5.560130f, 8.422710f }, { 0.010440f, 1.236480f, 8.385040f }, 6.201430f },
        { "WcHeadPart3", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.024660f, 3.580700f, 4.848880f }, { -0.014690f, 2.453860f, 4.833930f }, 6.548100f },
        { "WcHeadPart2", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.027810f, 5.540410f, 9.210650f }, { -0.152170f, 9.755100f, 5.399140f }, 5.261270f },

        { "WcSpine0Lower", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { -0.005410f, 4.649660f, 13.035200f }, { -0.005310f, 4.540300f, 3.668610f }, 7.864280f },
        { "WcSpine0Upper", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kWaist, 4, { -0.000110f, 4.707690f, 11.738770f }, { -0.000100f, 4.183320f, 9.274720f }, 8.728960f },

        { "WcSpine1LowerL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -3.214890f, 6.453080f, 12.093630f }, { -2.795920f, 6.198710f, 9.731420f }, 7.138250f },
        { "WcSpine1UpperR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 3.203960f, 6.453000f, 12.093650f }, { 2.785060f, 6.198640f, 9.731440f }, 7.138250f },

        { "WcSpine2Part5R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 5.776320f, 0.242960f, 16.767950f }, { 2.970300f, 3.263330f, 7.627240f }, 8.418500f },
        { "WcSpine2Part6", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 3.720380f, 6.522310f, 12.095750f }, { -3.694380f, 6.522160f, 12.095640f }, 6.225060f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { -0.005240f, 0.778850f, 17.065870f }, { -0.005200f, 2.167350f, 14.418900f }, 8.844080f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.624970f, -0.705740f, 25.480430f }, { -11.916570f, -1.588570f, 18.112060f }, 5.299220f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.625210f, -0.705810f, 25.480610f }, { 11.916810f, -1.588580f, 18.112240f }, 5.299220f },
        { "WcSpine2Part4L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -5.776250f, 0.242930f, 16.767970f }, { -2.970280f, 3.263300f, 7.627280f }, 8.418500f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, CD::kReshapeNone, 7, { -0.031000f, 1.938870f, 11.720210f }, { -0.005670f, -0.472360f, 2.036580f }, 5.861780f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.948180f, -1.569220f, -6.937540f }, { -0.792780f, 0.250990f, 9.737660f }, 6.614000f },
        { "WcThighPart1R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 1.708440f, -5.286180f, -3.433380f }, { 0.047480f, -2.048100f, 3.279030f }, 6.410370f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.506420f, 0.911400f, 14.862570f }, { -0.327510f, 0.228700f, 27.375290f }, 4.915140f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.689470f, 0.066710f, 11.175230f }, { -0.767600f, 0.051900f, 18.470960f }, 6.125510f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.239610f, -0.903140f, -0.734700f }, { -0.524090f, -2.162860f, 11.845010f }, 4.959540f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.233490f, -0.792420f, 14.056980f }, { 0.073660f, -0.102260f, 23.982610f }, 3.903970f },

        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { 0.542040f, -2.134520f, 3.230760f }, { 0.507600f, -2.886650f, 10.915730f }, 6.482820f },

        { "WcComUpper", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 4.214840f, -2.462560f, 6.540870f }, { -4.114160f, -2.551500f, 6.651710f }, 6.993630f },
        { "WcComLower", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 3.147640f, 1.334650f, 1.841520f }, { -3.047380f, 1.268490f, 1.923960f }, 5.201780f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.069030f, 1.139260f, 0.624840f }, { -2.342960f, -0.005210f, 8.312090f }, 1.989730f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.891670f, 0.895700f, -0.299890f }, { -5.508620f, -0.631920f, 6.084900f }, 1.808220f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.454450f, 0.468740f, -0.372220f }, { 0.804400f, -0.513870f, 6.512340f }, 1.808220f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.923450f, 2.183700f, -1.871900f }, { 1.410200f, 1.856480f, 7.729030f }, 3.329410f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.845780f, 1.670850f, 5.512190f }, { 0.791010f, 1.863250f, 14.019070f }, 2.967400f },

        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 0.820360f, 0.368010f, -3.353110f }, { 0.912330f, 0.391900f, 5.985060f }, 4.015270f },
        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 1.014040f, 0.389710f, 2.402720f }, { 1.582340f, 1.019410f, 15.391090f }, 3.330220f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.948160f, -1.569230f, -6.937560f }, { 0.792650f, 0.250880f, 9.737670f }, 6.614000f },
        { "WcThighPart1L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -1.708450f, -5.286210f, -3.433430f }, { -0.047550f, -2.048170f, 3.279020f }, 6.410370f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.506240f, 0.911250f, 14.862570f }, { 0.327210f, 0.228480f, 27.375290f }, 4.915140f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.689320f, 0.066590f, 11.175230f }, { 0.767390f, 0.051730f, 18.470970f }, 6.125510f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.239240f, -0.903470f, -0.734690f }, { 0.523880f, -2.162830f, 11.845050f }, 4.959540f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.233390f, -0.792310f, 14.056980f }, { -0.073550f, -0.101850f, 23.982600f }, 3.903970f },

        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { -0.543650f, -2.134990f, 3.233300f }, { -0.511500f, -2.887530f, 10.918240f }, 6.482820f },

        { "WcShlongPart2", 18, Frame::Node, 'C', CD::BodyPart::Shlong, kRescale, CD::kReshapeNone, 18, { -0.040570f, 4.207720f, 0.080340f }, { -0.061130f, -2.763770f, 0.124420f }, 1.595670f },

        { "WcShlongPart1", 19, Frame::Node, 'C', CD::BodyPart::Shlong, kRescale, CD::kReshapeNone, 19, { -1.089540f, 0.736620f, -0.166910f }, { 0.910090f, 0.711180f, -0.411860f }, 1.691470f },

        { "WcTailSeg1", 20, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 20, { -0.000100f, -2.709810f, 3.082080f }, { -0.000500f, -2.801510f, 11.697080f }, 4.241400f },

        { "WcTailSeg2", 21, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 21, { -0.000400f, -2.533310f, 2.553080f }, { -0.000300f, -1.852300f, 12.039080f }, 3.776900f },

        { "WcTailSeg3", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 22, { -0.000300f, -1.483290f, 2.211080f }, { -0.000310f, -2.381390f, 5.521080f }, 3.732100f },
        { "WcTailSeg4", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 22, { -0.000310f, -1.846990f, 8.729080f }, { -0.000210f, -2.354980f, 13.065080f }, 4.120600f },

        { "WcTailSeg5", 23, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 23, { -0.000210f, -2.098280f, 1.185080f }, { -0.000210f, -2.031060f, 13.725080f }, 3.355200f },

        { "WcTailSeg6", 24, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 24, { -0.000210f, -2.163360f, 0.525080f }, { -0.000310f, -2.745940f, 14.284080f }, 2.807000f },
        { "WcTailSeg7", 24, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 24, { -0.000310f, -2.728340f, 15.855080f }, { -0.000310f, -2.762740f, 19.804080f }, 1.842400f },
    };
    inline constexpr Bone kBones_ArgonianM[25] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 3 },
        { 4, Frame::RT, 10, 2 },
        { 5, Frame::RT, 12, 2 },
        { 6, Frame::RT, 14, 6 },
        { 7, Frame::RT, 20, 1 },
        { 8, Frame::RT, 21, 4 },
        { 9, Frame::RT, 25, 2 },
        { 10, Frame::RT, 27, 1 },
        { 11, Frame::RT, 28, 2 },
        { 12, Frame::RT, 30, 3 },
        { 13, Frame::RT, 33, 2 },
        { 14, Frame::RT, 35, 2 },
        { 15, Frame::RT, 37, 4 },
        { 16, Frame::RT, 41, 2 },
        { 17, Frame::RT, 43, 1 },
        { 18, Frame::Node, 44, 1 },
        { 19, Frame::Node, 45, 1 },
        { 20, Frame::Node, 46, 1 },
        { 21, Frame::Node, 47, 1 },
        { 22, Frame::Node, 48, 2 },
        { 23, Frame::Node, 50, 1 },
        { 24, Frame::Node, 51, 2 },
    };

    inline constexpr Row kRows_KhajiitM[51] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.113430f, 1.086570f, 0.644560f }, { 2.365110f, -0.029310f, 8.336770f }, 1.989730f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.938870f, 0.839840f, -0.276850f }, { 5.537490f, -0.663260f, 6.121240f }, 1.808220f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 0.502000f, 0.411850f, -0.354760f }, { -0.776790f, -0.545640f, 6.529680f }, 1.808220f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.924650f, 2.233280f, -1.850590f }, { -1.366730f, 1.909200f, 7.747950f }, 3.329410f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.816220f, 1.727280f, 5.533580f }, { -0.715230f, 1.914070f, 14.034730f }, 2.967400f },

        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -0.813870f, 0.382370f, -3.351800f }, { -0.914620f, 0.418010f, 5.986240f }, 4.015270f },
        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -1.012840f, 0.413350f, 2.403810f }, { -1.584480f, 1.065840f, 15.390910f }, 3.330220f },

        { "WcHeadLower", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.012730f, 2.122180f, 7.537270f }, { 0.012570f, 2.013260f, 6.281480f }, 7.323930f },
        { "WcHeadUpper", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.008080f, 4.371820f, 10.017170f }, { -0.046190f, 7.311790f, 3.975010f }, 6.219940f },

        { "WcSpine0Lower", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { -0.005410f, 4.649660f, 13.035200f }, { -0.005310f, 4.540300f, 3.668610f }, 7.864280f },
        { "WcSpine0Upper", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kWaist, 4, { -0.000110f, 4.707690f, 11.738770f }, { -0.000100f, 4.183320f, 9.274720f }, 8.728960f },

        { "WcSpine1LowerL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -3.214890f, 6.453080f, 12.093630f }, { -2.795920f, 6.198710f, 9.731420f }, 7.138250f },
        { "WcSpine1UpperR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 3.203960f, 6.453000f, 12.093650f }, { 2.785060f, 6.198640f, 9.731440f }, 7.138250f },

        { "WcSpine2Part5R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 5.776320f, 0.242960f, 16.767950f }, { 2.970300f, 3.263330f, 7.627240f }, 8.418500f },
        { "WcSpine2Part6", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 3.720380f, 6.522310f, 12.095750f }, { -3.694380f, 6.522160f, 12.095640f }, 6.225060f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { -0.005240f, 0.778850f, 17.065870f }, { -0.005200f, 2.167350f, 14.418900f }, 8.844080f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.624970f, -0.705740f, 25.480430f }, { -11.916570f, -1.588570f, 18.112060f }, 5.299220f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.625210f, -0.705810f, 25.480610f }, { 11.916810f, -1.588580f, 18.112240f }, 5.299220f },
        { "WcSpine2Part4L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -5.776250f, 0.242930f, 16.767970f }, { -2.970280f, 3.263300f, 7.627280f }, 8.418500f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, CD::kReshapeNone, 7, { -0.017220f, 0.624270f, 8.905380f }, { -0.003260f, -0.710190f, 0.198390f }, 6.486150f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.948180f, -1.569220f, -6.937540f }, { -0.792780f, 0.250990f, 9.737660f }, 6.614000f },
        { "WcThighPart1R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 1.708440f, -5.286180f, -3.433380f }, { 0.047480f, -2.048100f, 3.279030f }, 6.410370f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.506420f, 0.911400f, 14.862570f }, { -0.327510f, 0.228700f, 27.375290f }, 4.915140f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.689470f, 0.066710f, 11.175230f }, { -0.767600f, 0.051900f, 18.470960f }, 6.125510f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.239610f, -0.903140f, -0.734700f }, { -0.524090f, -2.162860f, 11.845010f }, 4.959540f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.233490f, -0.792420f, 14.056980f }, { 0.073660f, -0.102260f, 23.982610f }, 3.903970f },

        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { 0.542040f, -2.134520f, 3.230760f }, { 0.507600f, -2.886650f, 10.915730f }, 6.482820f },

        { "WcComUpper", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 4.214840f, -2.462560f, 6.540870f }, { -4.114160f, -2.551500f, 6.651710f }, 6.993630f },
        { "WcComLower", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kWaist, 11, { 3.147640f, 1.334650f, 1.841520f }, { -3.047380f, 1.268490f, 1.923960f }, 5.201780f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.069030f, 1.139260f, 0.624840f }, { -2.342960f, -0.005210f, 8.312090f }, 1.989730f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.891670f, 0.895700f, -0.299890f }, { -5.508620f, -0.631920f, 6.084900f }, 1.808220f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.454450f, 0.468740f, -0.372220f }, { 0.804400f, -0.513870f, 6.512340f }, 1.808220f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.923450f, 2.183700f, -1.871900f }, { 1.410200f, 1.856480f, 7.729030f }, 3.329410f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.845780f, 1.670850f, 5.512190f }, { 0.791010f, 1.863250f, 14.019070f }, 2.967400f },

        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 0.820360f, 0.368010f, -3.353110f }, { 0.912330f, 0.391900f, 5.985060f }, 4.015270f },
        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 1.014040f, 0.389710f, 2.402720f }, { 1.582340f, 1.019410f, 15.391090f }, 3.330220f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.948160f, -1.569230f, -6.937560f }, { 0.792650f, 0.250880f, 9.737670f }, 6.614000f },
        { "WcThighPart1L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -1.708450f, -5.286210f, -3.433430f }, { -0.047550f, -2.048170f, 3.279020f }, 6.410370f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.506240f, 0.911250f, 14.862570f }, { 0.327210f, 0.228480f, 27.375290f }, 4.915140f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.689320f, 0.066590f, 11.175230f }, { 0.767390f, 0.051730f, 18.470970f }, 6.125510f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.239240f, -0.903470f, -0.734690f }, { 0.523880f, -2.162830f, 11.845050f }, 4.959540f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.233390f, -0.792310f, 14.056980f }, { -0.073550f, -0.101850f, 23.982600f }, 3.903970f },

        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { -0.543650f, -2.134990f, 3.233300f }, { -0.511500f, -2.887530f, 10.918240f }, 6.482820f },

        { "WcShlongPart2", 18, Frame::Node, 'C', CD::BodyPart::Shlong, kRescale, CD::kReshapeNone, 18, { -0.040570f, 4.207720f, 0.080340f }, { -0.061130f, -2.763770f, 0.124420f }, 1.595670f },

        { "WcShlongPart1", 19, Frame::Node, 'C', CD::BodyPart::Shlong, kRescale, CD::kReshapeNone, 19, { -1.089540f, 0.736620f, -0.166910f }, { 0.910090f, 0.711180f, -0.411860f }, 1.691470f },

        { "WcTailSeg1", 20, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 20, { 0.000000f, 0.311490f, 1.982080f }, { 0.000000f, -0.502410f, 12.529080f }, 3.730400f },

        { "WcTailSeg2", 21, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 21, { 0.000000f, -1.096910f, 1.721080f }, { 0.000000f, -1.990400f, 12.537080f }, 3.513100f },

        { "WcTailSeg3", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 22, { 0.000000f, -1.973890f, 1.713080f }, { -0.000010f, -2.035190f, 5.465080f }, 3.507700f },
        { "WcTailSeg4", 22, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 22, { -0.000010f, -2.035090f, 8.785080f }, { -0.000010f, -2.086780f, 12.258080f }, 3.491200f },

        { "WcTailSeg5", 23, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 23, { -0.000010f, -2.082680f, 1.992080f }, { -0.000010f, -1.717760f, 11.788080f }, 3.524100f },

        { "WcTailSeg6", 24, Frame::Node, 'C', CD::BodyPart::Tail, kRescale, CD::kReshapeNone, 24, { -0.000010f, -1.683260f, 2.462080f }, { -0.000010f, -1.353540f, 15.403080f }, 4.024200f },
    };
    inline constexpr Bone kBones_KhajiitM[25] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 2 },
        { 4, Frame::RT, 9, 2 },
        { 5, Frame::RT, 11, 2 },
        { 6, Frame::RT, 13, 6 },
        { 7, Frame::RT, 19, 1 },
        { 8, Frame::RT, 20, 4 },
        { 9, Frame::RT, 24, 2 },
        { 10, Frame::RT, 26, 1 },
        { 11, Frame::RT, 27, 2 },
        { 12, Frame::RT, 29, 3 },
        { 13, Frame::RT, 32, 2 },
        { 14, Frame::RT, 34, 2 },
        { 15, Frame::RT, 36, 4 },
        { 16, Frame::RT, 40, 2 },
        { 17, Frame::RT, 42, 1 },
        { 18, Frame::Node, 43, 1 },
        { 19, Frame::Node, 44, 1 },
        { 20, Frame::Node, 45, 1 },
        { 21, Frame::Node, 46, 1 },
        { 22, Frame::Node, 47, 2 },
        { 23, Frame::Node, 49, 1 },
        { 24, Frame::Node, 50, 1 },
    };

    inline constexpr Row kRows_ChildVanilla[46] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.113440f, 1.086550f, 0.644560f }, { 2.365120f, -0.029330f, 8.336780f }, 1.989730f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.938870f, 0.839830f, -0.276830f }, { 5.537500f, -0.663280f, 6.121240f }, 1.808220f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 0.502020f, 0.411830f, -0.354750f }, { -0.776770f, -0.545660f, 6.529680f }, 1.808220f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -2.188260f, 1.865870f, -2.789270f }, { -1.383640f, 1.771380f, 7.250930f }, 3.486060f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.632190f, 1.414070f, 6.574390f }, { -0.910750f, 1.855950f, 14.919440f }, 2.902900f },

        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -1.415620f, -0.466190f, 1.398040f }, { -2.226570f, 0.418500f, 16.137110f }, 3.783540f },
        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -1.778300f, -0.033860f, -2.601260f }, { -2.424440f, 0.200660f, 7.167150f }, 4.210430f },

        { "WcHeadPart3", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { -0.002250f, 3.785440f, 9.674590f }, { -0.010570f, 3.791930f, 2.500370f }, 6.640800f },
        { "WcHeadPart1", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.030570f, 0.694720f, 9.746670f }, { 0.044050f, -0.592930f, 9.745700f }, 7.482110f },
        { "WcHeadPart2", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.027850f, 0.697280f, 7.081580f }, { 0.041340f, -0.590370f, 7.080610f }, 7.482110f },

        { "WcSpine0Lower", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { -0.213430f, 5.332600f, 11.518490f }, { 0.093440f, 4.975220f, 1.672980f }, 8.275270f },
        { "WcSpine0Upper", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kWaist, 4, { -0.000030f, 4.484810f, 10.548370f }, { -0.000030f, 4.097800f, 7.362540f }, 9.114780f },

        { "WcSpine1UpperL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -2.118930f, 6.464720f, 12.202940f }, { -1.891800f, 6.186830f, 9.622250f }, 7.709320f },
        { "WcSpine1LowerR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 2.220700f, 6.463120f, 12.188120f }, { 1.768290f, 6.188410f, 9.636920f }, 7.709320f },

        { "WcSpine2Part7R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 4.918220f, -0.897450f, 15.233740f }, { 2.533470f, 4.179900f, 1.309770f }, 7.654430f },
        { "WcSpine2Part6", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 4.011450f, 6.210750f, 10.007100f }, { -3.985570f, 6.210570f, 10.006980f }, 6.713910f },
        { "WcSpine2Part8L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -4.918010f, -0.897500f, 15.233710f }, { -2.533300f, 4.179850f, 1.309750f }, 7.654430f },
        { "WcSpine2Part4R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 4.405120f, 0.783650f, 16.480850f }, { 3.260790f, 4.627900f, 8.293240f }, 7.654410f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { -0.005440f, 2.477620f, 13.848890f }, { -0.005410f, 3.106000f, 11.204660f }, 8.041710f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.587450f, -0.999620f, 23.221100f }, { -11.172140f, -2.120760f, 18.393560f }, 5.004820f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.587590f, -0.999600f, 23.221230f }, { 11.172000f, -2.120670f, 18.393690f }, 5.004820f },
        { "WcSpine2Part5L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -4.405120f, 0.783630f, 16.480850f }, { -3.260810f, 4.627880f, 8.293240f }, 7.654410f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, CD::kReshapeNone, 7, { -0.013130f, 0.248070f, 11.733930f }, { -0.015820f, 0.474860f, -1.044810f }, 5.012460f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.999410f, -0.445370f, -3.171340f }, { 0.311760f, 0.804120f, 14.641740f }, 7.008430f },
        { "WcThighPart1R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 2.596210f, -4.340120f, -3.698490f }, { 1.561540f, -0.687380f, 2.926280f }, 6.410370f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.906180f, 2.380780f, 16.268690f }, { 0.585830f, 1.586020f, 29.597570f }, 5.238210f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.159400f, -0.024640f, 17.185330f }, { 0.175780f, 1.208670f, 23.971160f }, 5.797200f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -0.080190f, 0.882700f, 0.303250f }, { 0.504810f, -0.470130f, 14.550430f }, 5.617400f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { 0.599140f, 0.740100f, 12.399800f }, { 0.965550f, 0.136770f, 24.517410f }, 4.760440f },

        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -0.058240f, -3.615460f, 1.102000f }, { -0.099760f, -4.712410f, 8.745360f }, 6.482820f },

        { "WcComUpper", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, CD::kReshapeNone, 11, { 4.680520f, -2.338860f, 4.505480f }, { -3.855330f, -2.494040f, 4.598860f }, 7.167900f },
        { "WcComLower", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, CD::kReshapeNone, 11, { 4.027650f, 1.367210f, 2.185620f }, { -3.201820f, 1.235780f, 2.264700f }, 6.070880f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.069020f, 1.139260f, 0.624810f }, { -2.342950f, -0.005210f, 8.312060f }, 1.989730f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.891660f, 0.895700f, -0.299930f }, { -5.508610f, -0.631920f, 6.084870f }, 1.808220f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.454450f, 0.468740f, -0.372260f }, { 0.804400f, -0.513870f, 6.512310f }, 1.808220f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 2.177120f, 1.813740f, -2.812330f }, { 1.422670f, 1.719010f, 7.231770f }, 3.486060f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.662750f, 1.359050f, 6.553570f }, { 0.990250f, 1.801400f, 14.902690f }, 2.902900f },

        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 1.404770f, -0.494590f, 1.396350f }, { 2.214050f, 0.361810f, 16.137170f }, 3.783540f },
        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 1.777780f, -0.063270f, -2.602120f }, { 2.417610f, 0.150940f, 7.167160f }, 4.210430f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.999420f, -0.445380f, -3.171340f }, { -0.311780f, 0.804160f, 14.641730f }, 7.008430f },
        { "WcThighPart1L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -2.596200f, -4.340140f, -3.698480f }, { -1.561550f, -0.687370f, 2.926270f }, 6.410370f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.906200f, 2.380820f, 16.268690f }, { -0.585840f, 1.586100f, 29.597550f }, 5.238210f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.159380f, -0.024600f, 17.185330f }, { -0.175790f, 1.208740f, 23.971150f }, 5.797200f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 0.080240f, 0.882800f, 0.303160f }, { -0.504150f, -0.468610f, 14.550510f }, 5.617400f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { -0.598530f, 0.741420f, 12.399760f }, { -0.964390f, 0.139310f, 24.517450f }, 4.760440f },

        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 0.057560f, -3.615950f, 1.107100f }, { 0.096730f, -4.713290f, 8.750410f }, 6.482820f },
    };
    inline constexpr Bone kBones_ChildVanilla[18] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 3 },
        { 4, Frame::RT, 10, 2 },
        { 5, Frame::RT, 12, 2 },
        { 6, Frame::RT, 14, 8 },
        { 7, Frame::RT, 22, 1 },
        { 8, Frame::RT, 23, 4 },
        { 9, Frame::RT, 27, 2 },
        { 10, Frame::RT, 29, 1 },
        { 11, Frame::RT, 30, 2 },
        { 12, Frame::RT, 32, 3 },
        { 13, Frame::RT, 35, 2 },
        { 14, Frame::RT, 37, 2 },
        { 15, Frame::RT, 39, 4 },
        { 16, Frame::RT, 43, 2 },
        { 17, Frame::RT, 45, 1 },
    };

    inline constexpr Row kRows_RsGirl[43] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.387060f, 0.930440f, -1.227570f }, { 2.372030f, 0.181450f, 3.488240f }, 1.540160f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 3.055520f, 0.725470f, -1.999110f }, { 4.653810f, -0.262370f, 2.314690f }, 1.410100f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 1.051680f, 0.335520f, -1.976410f }, { 0.282890f, -0.202920f, 2.284640f }, 1.444060f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.358180f, 2.961490f, -2.736600f }, { -0.957470f, 2.408870f, 6.178290f }, 3.086950f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -0.849860f, 2.477380f, 6.523620f }, { -0.263590f, 2.317380f, 13.771840f }, 2.408890f },

        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { 0.062190f, 0.777590f, -3.989700f }, { -0.468580f, 0.550920f, 4.117210f }, 3.484380f },
        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -0.873180f, 0.611660f, 3.868330f }, { -1.388690f, 0.617950f, 14.956980f }, 2.863080f },

        { "WcHeadPart3", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.002120f, 3.412470f, 7.496880f }, { -0.005410f, 3.418340f, 1.000290f }, 6.013540f },
        { "WcHeadPart1", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.032110f, 0.613780f, 7.562030f }, { 0.044330f, -0.552250f, 7.561150f }, 6.775380f },
        { "WcHeadPart2", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.029390f, 0.615990f, 5.148690f }, { 0.041590f, -0.550030f, 5.147810f }, 6.775390f },

        { "WcSpine0Lower", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kWaist, 4, { 0.000030f, 2.910350f, 12.095120f }, { 0.000060f, 2.487140f, 9.278970f }, 9.340000f },
        { "WcSpine0Upper", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { -0.005120f, 3.609170f, 15.739670f }, { -0.005000f, 3.221700f, 6.169150f }, 7.201070f },

        { "WcSpine1LowerL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -3.005410f, 4.795120f, 12.478300f }, { -2.656170f, 4.659020f, 10.317800f }, 6.727330f },
        { "WcSpine1UpperR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 2.994810f, 4.799000f, 12.468900f }, { 2.645840f, 4.659580f, 10.316460f }, 6.726820f },

        { "WcSpine2Part4L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -4.949730f, -0.412310f, 15.441920f }, { -4.005140f, 2.877530f, 8.188530f }, 6.623800f },
        { "WcSpine2Part6", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 3.879780f, 3.366560f, 9.945860f }, { -3.856120f, 3.362720f, 9.949850f }, 6.495360f },
        { "WcSpine2Part5R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 4.930490f, -0.401040f, 15.445690f }, { 4.006450f, 2.876630f, 8.187900f }, 6.625670f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { -0.005200f, -0.486190f, 15.933030f }, { -0.005130f, 0.596960f, 13.859160f }, 6.912980f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.274720f, -1.353510f, 21.872560f }, { -9.788340f, -2.110890f, 17.779200f }, 4.374800f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.274680f, -1.353580f, 21.872600f }, { 9.788210f, -2.110820f, 17.779310f }, 4.374830f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, CD::kReshapeNone, 7, { -0.002220f, -0.845650f, 8.878720f }, { -0.001690f, -0.792410f, -1.538810f }, 4.325510f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -2.042220f, -2.213820f, -4.999980f }, { -1.885180f, -1.042330f, 9.645110f }, 5.829120f },
        { "WcThighPart1R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -0.944090f, -4.477270f, -4.917240f }, { -1.928400f, -2.093970f, 1.450330f }, 5.741510f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -1.388590f, -0.319750f, 13.930320f }, { -1.378990f, -0.961740f, 25.276560f }, 4.673820f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -1.839750f, -2.107790f, 11.232950f }, { -1.595710f, -1.051490f, 16.986570f }, 4.967650f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -1.495820f, -1.802480f, -3.115980f }, { -1.350390f, -1.746000f, 9.992440f }, 4.963320f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -1.294940f, -1.030460f, 11.871650f }, { -0.968340f, -0.346870f, 23.793960f }, 3.948990f },

        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -1.043440f, 1.374820f, 2.327530f }, { -0.393290f, -0.102000f, 9.350300f }, 6.055870f },

        { "WcCom", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, CD::kReshapeNone, 11, { 4.283530f, -2.557020f, 6.759560f }, { -4.286130f, -2.513570f, 6.721740f }, 7.153450f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.336760f, 0.990160f, -1.248160f }, { -2.328830f, 0.234850f, 3.424180f }, 1.540150f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -3.002960f, 0.787870f, -2.022400f }, { -4.616950f, -0.217500f, 2.298270f }, 1.410100f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.994130f, 0.390710f, -1.985540f }, { -0.245180f, -0.152110f, 2.216040f }, 1.451870f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.362210f, 2.921460f, -2.752190f }, { 0.999590f, 2.364090f, 6.163990f }, 3.087180f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 0.895640f, 2.433680f, 6.507960f }, { 0.343990f, 2.272920f, 13.759410f }, 2.408780f },

        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { -0.048830f, 0.777520f, -3.991260f }, { 0.466140f, 0.537120f, 4.102910f }, 3.483800f },
        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 0.876490f, 0.588460f, 3.860910f }, { 1.376860f, 0.578990f, 14.952630f }, 2.864120f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 2.045980f, -2.225100f, -5.012240f }, { 1.885150f, -1.042230f, 9.644310f }, 5.831550f },
        { "WcThighPart1L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 0.950820f, -4.497140f, -4.933830f }, { 1.929170f, -2.097980f, 1.458560f }, 5.750660f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 1.388550f, -0.319360f, 13.934710f }, { 1.378890f, -0.963660f, 25.273450f }, 4.675750f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 1.839840f, -2.108360f, 11.237140f }, { 1.595100f, -1.047990f, 17.007610f }, 4.963700f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 1.495510f, -1.803990f, -3.115730f }, { 1.350380f, -1.745140f, 9.992620f }, 4.964510f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 1.295050f, -1.029420f, 11.871760f }, { 0.972110f, -0.333070f, 23.137400f }, 3.987350f },

        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 0.984190f, 1.837950f, 2.392930f }, { 0.390450f, -0.102960f, 9.353250f }, 6.107400f },
    };
    inline constexpr Bone kBones_RsGirl[18] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 3 },
        { 4, Frame::RT, 10, 2 },
        { 5, Frame::RT, 12, 2 },
        { 6, Frame::RT, 14, 6 },
        { 7, Frame::RT, 20, 1 },
        { 8, Frame::RT, 21, 4 },
        { 9, Frame::RT, 25, 2 },
        { 10, Frame::RT, 27, 1 },
        { 11, Frame::RT, 28, 1 },
        { 12, Frame::RT, 29, 3 },
        { 13, Frame::RT, 32, 2 },
        { 14, Frame::RT, 34, 2 },
        { 15, Frame::RT, 36, 4 },
        { 16, Frame::RT, 40, 2 },
        { 17, Frame::RT, 42, 1 },
    };

    inline constexpr Row kRows_RsBoy[43] = {

        { "WcHandPart2R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.103900f, 1.028440f, 0.657160f }, { 2.133220f, 0.124540f, 6.382270f }, 1.790910f },
        { "WcHandPart1R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 2.850890f, 0.798470f, -0.228030f }, { 4.855340f, -0.404930f, 4.982240f }, 1.634130f },
        { "WcHandPart3R", 0, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 0, { 0.602630f, 0.374940f, -0.220530f }, { -0.359090f, -0.334010f, 4.946380f }, 1.655580f },

        { "WcForearmUpperR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -1.429490f, 2.692810f, -1.908280f }, { -1.007230f, 2.100900f, 7.478830f }, 3.258860f },
        { "WcForearmLowerR", 1, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 1, { -0.894960f, 2.173010f, 7.840220f }, { -0.225870f, 2.045120f, 15.506420f }, 2.602100f },

        { "WcUpperArmUpperR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { 0.072550f, -0.545990f, -3.262410f }, { -1.158850f, 0.584780f, 6.422390f }, 4.013840f },
        { "WcUpperArmLowerR", 2, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kUpperArms, 2, { -0.112590f, -1.085520f, 1.117260f }, { -1.677820f, 0.921350f, 15.013310f }, 3.406450f },

        { "WcHeadPart3", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.002120f, 3.412470f, 7.496880f }, { -0.005410f, 3.418340f, 1.000290f }, 6.013540f },
        { "WcHeadPart1", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.032110f, 0.613780f, 7.562030f }, { 0.044330f, -0.552250f, 7.561150f }, 6.775380f },
        { "WcHeadPart2", 3, Frame::RT, 'C', CD::BodyPart::None, kRescale, BS::kHead, 3, { 0.029390f, 0.615990f, 5.148690f }, { 0.041590f, -0.550030f, 5.147810f }, 6.775390f },

        { "WcSpine0Lower", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kWaist, 4, { -0.263860f, 3.142240f, 12.172300f }, { -0.215550f, 3.002450f, 9.142930f }, 9.685170f },
        { "WcSpine0Upper", 4, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kWaist, 4, { 0.255430f, 3.540650f, 16.043640f }, { 0.537670f, 4.171860f, 5.479980f }, 7.778500f },

        { "WcSpine1UpperR", 5, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { 3.031290f, 4.842280f, 12.613760f }, { 2.670380f, 4.787310f, 10.199970f }, 7.346230f },
        { "WcSpine1LowerL", 5, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kBelly, 5, { -3.041580f, 4.842260f, 12.613730f }, { -2.680860f, 4.787300f, 10.199950f }, 7.346220f },

        { "WcSpine2Part4L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -5.099510f, -0.485780f, 15.589350f }, { -3.973170f, 2.992380f, 7.941320f }, 7.144240f },
        { "WcSpine2Part6", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 4.262640f, 3.362670f, 9.949670f }, { -4.238500f, 3.362420f, 9.949540f }, 7.137160f },
        { "WcSpine2Part5R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 5.099620f, -0.485520f, 15.589340f }, { 3.973100f, 2.992420f, 7.941310f }, 7.144240f },
        { "WcSpine2Part3", 6, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell | kTipsOnShape, BS::kChest, 6, { -0.005060f, 0.987170f, 13.120440f }, { -0.005040f, 1.575670f, 10.685060f }, 7.505850f },
        { "WcSpine2Part2L", 6, Frame::RT, 'L', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { 0.547760f, -1.331050f, 21.983880f }, { -11.141750f, -1.307140f, 17.673160f }, 4.712300f },
        { "WcSpine2Part1R", 6, Frame::RT, 'R', CD::BodyPart::None, kRescale | kArmourShell, BS::kChest, 6, { -0.547800f, -1.331060f, 21.984000f }, { 11.142020f, -1.306390f, 17.673440f }, 4.712300f },

        { "WcNeck", 7, Frame::RT, 'C', CD::BodyPart::None, kRescale | kArmourShell, CD::kReshapeNone, 7, { -0.002030f, -0.851640f, 8.570390f }, { -0.001610f, -0.797060f, -1.270760f }, 4.078370f },

        { "WcThighPart2R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -1.173560f, -0.762020f, -2.873710f }, { -1.728730f, -0.554440f, 12.059670f }, 5.901540f },
        { "WcThighPart1R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { 0.059480f, -4.253110f, -3.671390f }, { -1.967020f, -1.335370f, 2.397280f }, 5.717610f },
        { "WcThighPart4R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -1.735000f, 0.277590f, 15.130000f }, { -2.214690f, -0.818720f, 26.482710f }, 4.787270f },
        { "WcThighPart3R", 8, Frame::RT, 'R', CD::BodyPart::None, kRescale, BS::kThighs, 8, { -1.403130f, -0.950060f, 12.815040f }, { -1.717580f, -0.364550f, 18.359580f }, 4.802700f },

        { "WcCalfUpperR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -1.757830f, -1.834060f, -2.939470f }, { -1.612190f, -1.739050f, 9.864410f }, 4.890060f },
        { "WcCalfLowerR", 9, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 9, { -1.554880f, -1.020870f, 11.898530f }, { -1.228280f, -0.337280f, 23.820840f }, 3.948990f },

        { "WcFootForwardR", 10, Frame::RT, 'R', CD::BodyPart::None, kRescale, CD::kReshapeNone, 10, { -1.911870f, 0.860070f, 1.867640f }, { -1.850910f, -0.617460f, 8.914320f }, 6.044900f },

        { "WcCom", 11, Frame::RT, 'C', CD::BodyPart::None, kRescale, CD::kReshapeNone, 11, { 4.136360f, -1.620090f, 5.732960f }, { -4.937110f, -1.702310f, 5.626060f }, 7.027330f },

        { "WcHandPart2L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.059280f, 1.081180f, 0.637530f }, { -2.097580f, 0.169410f, 6.310580f }, 1.790900f },
        { "WcHandPart1L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -2.803650f, 0.854280f, -0.250690f }, { -4.827280f, -0.370240f, 4.967400f }, 1.634130f },
        { "WcHandPart3L", 12, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 12, { -0.552160f, 0.426530f, -0.232000f }, { 0.388170f, -0.292230f, 4.869290f }, 1.660510f },

        { "WcForearmUpperL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 1.434610f, 2.650430f, -1.926220f }, { 1.052210f, 2.053780f, 7.462300f }, 3.258860f },
        { "WcForearmLowerL", 13, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 13, { 0.942800f, 2.127030f, 7.824340f }, { 0.311250f, 1.999290f, 15.493670f }, 2.602020f },

        { "WcUpperArmUpperL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { -0.079620f, -0.546770f, -3.265500f }, { 1.158730f, 0.554950f, 6.421800f }, 4.013840f },
        { "WcUpperArmLowerL", 14, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kUpperArms, 14, { 0.093170f, -1.093160f, 1.113850f }, { 1.674090f, 0.874380f, 15.013590f }, 3.406450f },

        { "WcThighPart2L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 1.173540f, -0.762030f, -2.873720f }, { 1.728740f, -0.554380f, 12.059670f }, 5.901540f },
        { "WcThighPart1L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { -0.059490f, -4.253120f, -3.671380f }, { 1.967010f, -1.335360f, 2.397280f }, 5.717610f },
        { "WcThighPart4L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 1.735000f, 0.277660f, 15.129990f }, { 2.214370f, -0.818780f, 26.482680f }, 4.787270f },
        { "WcThighPart3L", 15, Frame::RT, 'L', CD::BodyPart::None, kRescale, BS::kThighs, 15, { 1.403140f, -0.950000f, 12.815030f }, { 1.717560f, -0.364480f, 18.359570f }, 4.802700f },

        { "WcCalfUpperL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 1.757380f, -1.834420f, -2.939290f }, { 1.612180f, -1.738220f, 9.864590f }, 4.890060f },
        { "WcCalfLowerL", 16, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 16, { 1.555000f, -1.019840f, 11.898640f }, { 1.232070f, -0.323490f, 23.164280f }, 3.987350f },

        { "WcFootForwardL", 17, Frame::RT, 'L', CD::BodyPart::None, kRescale, CD::kReshapeNone, 17, { 1.864670f, 1.298760f, 1.922340f }, { 1.848110f, -0.618640f, 8.917660f }, 6.094500f },
    };
    inline constexpr Bone kBones_RsBoy[18] = {
        { 0, Frame::RT, 0, 3 },
        { 1, Frame::RT, 3, 2 },
        { 2, Frame::RT, 5, 2 },
        { 3, Frame::RT, 7, 3 },
        { 4, Frame::RT, 10, 2 },
        { 5, Frame::RT, 12, 2 },
        { 6, Frame::RT, 14, 6 },
        { 7, Frame::RT, 20, 1 },
        { 8, Frame::RT, 21, 4 },
        { 9, Frame::RT, 25, 2 },
        { 10, Frame::RT, 27, 1 },
        { 11, Frame::RT, 28, 1 },
        { 12, Frame::RT, 29, 3 },
        { 13, Frame::RT, 32, 2 },
        { 14, Frame::RT, 34, 2 },
        { 15, Frame::RT, 36, 4 },
        { 16, Frame::RT, 40, 2 },
        { 17, Frame::RT, 42, 1 },
    };

    inline constexpr FamilyData kFamilies[kFamilyCount] = {
        { CD::Family::HumanF, "human_F", "0282554e6042a16031e0ee4821eeecb4", 5, Frame::RT, false, 56, 23, 18, 21, 28, 13, 4, 2, 7, 0, 7,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_HumanF, kRows_HumanF },
        { CD::Family::ErinF, "erin_F", "7e6b100bdb5d23ba9102ab81958ba40c", 5, Frame::RT, false, 49, 18, 18, 21, 28, 6, 4, 2, 0, 0, 7,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_ErinF, kRows_ErinF },
        { CD::Family::ArgonianF, "argonian_F", "09adaf092675fe031ec0423ba8fd2f47", 5, Frame::RT, false, 56, 23, 18, 21, 28, 13, 4, 2, 7, 0, 7,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_ArgonianF, kRows_ArgonianF },
        { CD::Family::KhajiitF, "khajiit_F", "79577f57ebc5b912452631f9e3ea2b59", 5, Frame::RT, false, 54, 23, 18, 20, 28, 12, 4, 2, 6, 0, 8,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_KhajiitF, kRows_KhajiitF },
        { CD::Family::HumanM, "human_M", "2eeeed8647c3d232d9deb3e6d0f4d82e", 5, Frame::RT, false, 46, 20, 18, 16, 28, 2, 0, 0, 0, 2, 4,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_HumanM, kRows_HumanM },
        { CD::Family::ArgonianM, "argonian_M", "1b7cc0a44a7dbb1b5dab61ad379904aa", 5, Frame::RT, false, 53, 25, 18, 16, 28, 9, 0, 0, 7, 2, 5,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_ArgonianM, kRows_ArgonianM },
        { CD::Family::KhajiitM, "khajiit_M", "a1f340abbdadcb482ac11c7d89d1a54c", 5, Frame::RT, false, 51, 25, 18, 15, 28, 8, 0, 0, 6, 2, 5,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_KhajiitM, kRows_KhajiitM },
        { CD::Family::ChildVanilla, "child_vanilla", "ad08647f2640002ba02669bb11ebef97", 5, Frame::RT, true, 46, 18, 18, 18, 28, 0, 0, 0, 0, 0, 4,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_ChildVanilla, kRows_ChildVanilla },
        { CD::Family::RsGirl, "rs_girl", "6e39c6940246caa45cdc9f6b5cb5ffb5", 5, Frame::RT, true, 43, 18, 18, 15, 28, 0, 0, 0, 0, 0, 4,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_RsGirl, kRows_RsGirl },
        { CD::Family::RsBoy, "rs_boy", "bf0547f62cc6192b70043e22b600a50e", 5, Frame::RT, true, 43, 18, 18, 15, 28, 0, 0, 0, 0, 0, 4,
          { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }, { 12, 13, 14, -1, -1, -1, -1, -1, 15, 16, 17, -1 },
          kBones_RsBoy, kRows_RsBoy },
    };

    constexpr const FamilyData* FamilyDataOf(CD::Family id) {
        for (const FamilyData& f : kFamilies)
            if (f.id == id) return &f;
        return nullptr;
    }

    constexpr const Bone* BoneOf(const FamilyData& f, int slot, bool left) {
        if (slot < 0 || slot >= 12) return nullptr;
        const int i = left ? f.boneOfSlotL[slot] : f.boneOfSlot[slot];
        return i < 0 ? nullptr : &f.bones[i];
    }

    constexpr bool SelfCheckFamily(const FamilyData& f) {
        int rows = 0, body = 0, core = 0, limbs = 0, part = 0, breast = 0, butt = 0, tail = 0, shlong = 0, tips = 0, mapped = 0;
        for (int s = 0; s < 12; ++s) mapped += (f.boneOfSlot[s] >= 0) + (f.boneOfSlotL[s] >= 0);
        for (int bi = 0; bi < f.boneCount; ++bi) {
            const Bone& b = f.bones[bi];
            if (b.first != rows || b.count == 0 || b.count > kMaxRowsPerBone || b.node >= kNodeCount) return false;
            const Node& n = kNodes[b.node];
            const bool rider = n.slot < 0;
            if (rider != (b.frame == Frame::Node) || rider != (bi >= f.bodyBoneCount)) return false;
            if (!rider) {
                ++body;
                if (b.frame != f.bodyFrame || (n.left ? f.boneOfSlotL[n.slot] : f.boneOfSlot[n.slot]) != bi) return false;
            } else if (n.rideNode < 0) return false;
            for (int k = 0; k < b.count; ++k) {
                const Row& r = f.rows[b.first + k];
                if (r.bone != bi || r.node != b.node || r.frame != b.frame) return false;
                if (r.side != 'R' && r.side != 'L' && r.side != 'C') return false;
                if (!(r.r > 0.0f)) return false;
                if (r.a[0] == r.b[0] && r.a[1] == r.b[1] && r.a[2] == r.b[2]) return false;
                for (int j = 0; j < 3; ++j)
                    if (!(r.a[j] == r.a[j]) || !(r.b[j] == r.b[j])) return false;
                if (((r.flags & kBreastSize) != 0) != (r.owner == CD::BodyPart::Breast)) return false;
                if (((r.flags & kButtSize) != 0) != (r.owner == CD::BodyPart::Butt)) return false;
                if ((r.flags & kGrowShare) != 0 && (r.flags & kArmourShell) == 0) return false;
                if (rider != (r.owner == CD::BodyPart::Tail || r.owner == CD::BodyPart::Shlong)) return false;
                if (!rider) ((n.slot == 3 || (n.slot >= 4 && n.slot <= 7) || n.slot == 11) ? core : limbs) += 1;
                if (r.owner != CD::BodyPart::None) ++part;
                breast += r.owner == CD::BodyPart::Breast;
                butt += r.owner == CD::BodyPart::Butt;
                tail += r.owner == CD::BodyPart::Tail;
                shlong += r.owner == CD::BodyPart::Shlong;
                tips += (r.flags & kTipsOnShape) != 0;
            }
            rows += b.count;
        }
        return rows == f.rowCount && body == f.bodyBoneCount && mapped == f.bodyBoneCount && core == f.coreRows &&
               limbs == f.limbRows && part == f.partOwned && breast == f.breastRows && butt == f.buttRows && tail == f.tailRows &&
               shlong == f.shlongRows && tips == f.tipsRows && f.bodyFrame == Frame::RT;
    }
    constexpr bool SelfCheck() {
        int total = 0;
        for (int i = 0; i < kFamilyCount; ++i) {
            if (!SelfCheckFamily(kFamilies[i])) return false;
            for (int j = 0; j < i; ++j)
                if (kFamilies[j].id == kFamilies[i].id) return false;
            total += kFamilies[i].rowCount;
        }
        return total == kRowTotal;
    }
    static_assert(SelfCheck(), "WorldColliderData.inc is inconsistent - regenerate it with tools/ppb-scratch/wcdata/gen_wc_data.py, never edit it");

    static_assert(static_cast<int>(CD::Family::HumanF) == 1 &&
                  static_cast<int>(CD::Family::ErinF) == 2 &&
                  static_cast<int>(CD::Family::ArgonianF) == 3 &&
                  static_cast<int>(CD::Family::KhajiitF) == 4 &&
                  static_cast<int>(CD::Family::HumanM) == 5 &&
                  static_cast<int>(CD::Family::ArgonianM) == 6 &&
                  static_cast<int>(CD::Family::KhajiitM) == 7 &&
                  static_cast<int>(CD::Family::ChildVanilla) == 8 &&
                  static_cast<int>(CD::Family::RsGirl) == 9 &&
                  static_cast<int>(CD::Family::RsBoy) == 10,
                  "CapsuleDescriptor::Family values differ from the ones this table was generated against - regenerate");
    static_assert(static_cast<int>(CD::BodyPart::None) == 0 && static_cast<int>(CD::BodyPart::Breast) == 1 && static_cast<int>(CD::BodyPart::Butt) == 2 && static_cast<int>(CD::BodyPart::Shlong) == 6 && static_cast<int>(CD::BodyPart::Tail) == 7,
                  "CapsuleDescriptor::BodyPart values differ - regenerate");
    static_assert(BS::kChest == 0 && BS::kBelly == 2 && BS::kWaist == 3 && BS::kThighs == 5 && BS::kUpperArms == 6 && BS::kHead == 7 && CD::kReshapeNone == -1,
                  "BodyScale::Region / kReshapeNone differ - regenerate");
}
