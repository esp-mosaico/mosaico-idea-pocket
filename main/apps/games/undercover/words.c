// SPDX-License-Identifier: Apache-2.0
#include "app_private.h"

/* cat: 0=All/Daily, 1=Food, 2=Life/Places, 3=Tech/Pop */
static const uc_word_pair_t k_words[] = {
    {"牛奶", "豆浆", "Milk", "Soy Milk", 1},
    {"包子", "馒头", "Steamed Bun", "Plain Bun", 1},
    {"饺子", "馄饨", "Dumpling", "Wonton", 1},
    {"可乐", "雪碧", "Cola", "Sprite", 1},
    {"西瓜", "哈密瓜", "Watermelon", "Melon", 1},
    {"奶茶", "咖啡", "Milk Tea", "Coffee", 1},
    {"火锅", "麻辣烫", "Hotpot", "Malatang", 1},
    {"薯条", "薯片", "Fries", "Chips", 1},
    {"面包", "蛋糕", "Bread", "Cake", 1},
    {"米饭", "粥", "Rice", "Porridge", 1},
    {"草莓", "樱桃", "Strawberry", "Cherry", 1},
    {"橙子", "橘子", "Orange", "Tangerine", 1},
    {"酸奶", "冰淇淋", "Yogurt", "Ice Cream", 1},
    {"煎蛋", "茶叶蛋", "Fried Egg", "Tea Egg", 1},
    {"披萨", "汉堡", "Pizza", "Burger", 1},
    {"寿司", "饭团", "Sushi", "Onigiri", 1},
    {"香蕉", "芒果", "Banana", "Mango", 1},
    {"番茄", "圣女果", "Tomato", "Cherry Tomato", 1},
    {"牛肉", "羊肉", "Beef", "Lamb", 1},
    {"烤串", "炸鸡", "BBQ Skewer", "Fried Chicken", 1},
    {"红茶", "绿茶", "Black Tea", "Green Tea", 1},
    {"柠檬", "青柠", "Lemon", "Lime", 1},
    {"巧克力", "糖果", "Chocolate", "Candy", 1},
    {"苹果", "梨", "Apple", "Pear", 1},

    {"牙刷", "牙膏", "Toothbrush", "Toothpaste", 2},
    {"枕头", "抱枕", "Pillow", "Cushion", 2},
    {"雨伞", "雨衣", "Umbrella", "Raincoat", 2},
    {"眼镜", "墨镜", "Glasses", "Sunglasses", 2},
    {"地铁", "公交", "Subway", "Bus", 2},
    {"电梯", "扶梯", "Elevator", "Escalator", 2},
    {"高铁", "飞机", "High-Speed Rail", "Airplane", 2},
    {"手表", "手环", "Watch", "Smart Band", 2},
    {"沙发", "椅子", "Sofa", "Chair", 2},
    {"台灯", "手电筒", "Desk Lamp", "Flashlight", 2},
    {"空调", "风扇", "AC", "Fan", 2},
    {"自行车", "电动车", "Bicycle", "E-Bike", 2},
    {"背包", "行李箱", "Backpack", "Suitcase", 2},
    {"纸巾", "湿巾", "Tissue", "Wet Wipe", 2},
    {"棉被", "毛毯", "Quilt", "Blanket", 2},
    {"镜子", "窗户", "Mirror", "Window", 2},
    {"铅笔", "钢笔", "Pencil", "Fountain Pen", 2},
    {"图书馆", "书店", "Library", "Bookstore", 2},
    {"酒店", "民宿", "Hotel", "Homestay", 2},
    {"海边", "泳池", "Beach", "Pool", 2},
    {"公园", "广场", "Park", "Plaza", 2},
    {"毛衣", "卫衣", "Sweater", "Hoodie", 2},
    {"运动鞋", "帆布鞋", "Sneakers", "Canvas Shoes", 2},
    {"手套", "袜子", "Gloves", "Socks", 2},

    {"手机", "平板", "Phone", "Tablet", 3},
    {"微信", "QQ", "WeChat", "QQ", 3},
    {"键盘", "鼠标", "Keyboard", "Mouse", 3},
    {"耳机", "音箱", "Headphones", "Speaker", 3},
    {"相机", "摄像机", "Camera", "Camcorder", 3},
    {"充电宝", "充电器", "Power Bank", "Charger", 3},
    {"电脑", "电视", "Computer", "TV", 3},
    {"Wi-Fi", "蓝牙", "Wi-Fi", "Bluetooth", 3},
    {"路由器", "交换机", "Router", "Switch", 3},
    {"二维码", "条形码", "QR Code", "Barcode", 3},
    {"机器人", "无人机", "Robot", "Drone", 3},
    {"U盘", "硬盘", "USB Drive", "Hard Drive", 3},
    {"电影", "电视剧", "Movie", "TV Series", 3},
    {"抖音", "B站", "TikTok", "Bilibili", 3},
    {"外卖", "快递", "Takeout", "Parcel", 3},
    {"导航", "地图", "Navigation", "Map", 3},
    {"黑客", "程序员", "Hacker", "Programmer", 3},
    {"太空", "宇宙", "Space", "Universe", 3},
    {"火星", "月球", "Mars", "Moon", 3},
    {"火箭", "卫星", "Rocket", "Satellite", 3},
    {"游戏机", "掌机", "Console", "Handheld", 3},
    {"打印机", "扫描仪", "Printer", "Scanner", 3},
    {"电台", "播客", "Radio", "Podcast", 3},
    {"指纹", "人脸", "Fingerprint", "Face ID", 3},

    {"小狗", "小猫", "Dog", "Cat", 0},
    {"老虎", "狮子", "Tiger", "Lion", 0},
    {"熊猫", "北极熊", "Panda", "Polar Bear", 0},
    {"蝴蝶", "蜜蜂", "Butterfly", "Bee", 0},
    {"玫瑰", "郁金香", "Rose", "Tulip", 0},
    {"医生", "护士", "Doctor", "Nurse", 0},
    {"老师", "教授", "Teacher", "Professor", 0},
    {"警察", "保安", "Police", "Guard", 0},
    {"篮球", "足球", "Basketball", "Soccer", 0},
    {"羽毛球", "乒乓球", "Badminton", "Ping-Pong", 0},
    {"吉他", "尤克里里", "Guitar", "Ukulele", 0},
    {"钢琴", "电子琴", "Piano", "Keyboard", 0},
    {"春天", "秋天", "Spring", "Autumn", 0},
    {"下雪", "下雨", "Snow", "Rain", 0},
    {"日出", "日落", "Sunrise", "Sunset", 0},
    {"微笑", "大笑", "Smile", "Laugh", 0},
    {"结婚", "订婚", "Wedding", "Engagement", 0},
    {"生日", "纪念日", "Birthday", "Anniversary", 0},
    {"跑步", "散步", "Running", "Walking", 0},
    {"唱歌", "跳舞", "Singing", "Dancing", 0},
    {"魔术", "杂技", "Magic", "Acrobatics", 0},
    {"童话", "神话", "Fairy Tale", "Myth", 0},
    {"超人", "蜘蛛侠", "Superman", "Spider-Man", 0},
    {"海豚", "鲸鱼", "Dolphin", "Whale", 0},
};

unsigned uc_words_count(void) { return (unsigned)(sizeof(k_words) / sizeof(k_words[0])); }

const uc_word_pair_t *uc_words_get(unsigned idx)
{
    unsigned n = uc_words_count();
    return &k_words[idx % n];
}

const char *uc_cat_name(uint8_t cat, bool en)
{
    static const char *const zh[UC_CAT_COUNT] = {"全部", "美食", "生活", "科技"};
    static const char *const ev[UC_CAT_COUNT] = {"All", "Food", "Life", "Tech"};
    if (cat >= UC_CAT_COUNT) cat = 0u;
    return en ? ev[cat] : zh[cat];
}
