@routing @car
Feature: Car - Handle physical limitation

    Background:
        Given the profile "car"

    Scenario: Car - Use a narrow way
        Then routability should be
            | highway | width  | narrow | bothw |
            | primary |        |        | x     |
            | primary | narrow |        | x     |
            | primary |        | yes    | x     |
            | primary | 1.8    |        |       |
            | primary | 1.9    |        |       |
            | primary | 2.0    |        | x     |
            | primary | 2.1    |        | x     |
            | primary | 1m     |        |       |
            | primary | 1 m    |        |       |
            | primary | 3 m    |        | x     |
            | primary | 6'     |        |       |
            | primary | 6'0"   |        |       |
            | primary | 6'2"   |        |       |
            | primary | 6'3"   |        | x     |
            | primary | 7'     |        | x     |
            | primary | 7'0"   |        | x     |

    Scenario: Car - Limited by width
        Then routability should be
            | highway | maxwidth:physical | maxwidth | width | est_width | bothw |
            | primary | 1                 |          |       |           |       |
            | primary | 3                 |          |       |           | x     |
            | primary |                   | 1        |       |           |       |
            | primary |                   | 3        |       |           | x     |
            | primary |                   |          | 1     |           |       |
            | primary |                   |          | 3     |           | x     |
            | primary |                   |          |       | 1         |       |
            | primary |                   |          |       | 3         | x     |

    Scenario: Car - Limited by height
        Then routability should be
            | highway | maxheight:physical | maxheight | bothw |
            | primary |                    |           | x     |
            | primary | 1                  |           |       |
            | primary | 3                  |           | x     |
            | primary |                    | 1         |       |
            | primary |                    | 8'        | x     |
            | primary |                    | 3         | x     |
            | primary |                    | default   | x     |
            | primary |                    | none      | x     |
            | primary |                    | no-sign   | x     |
            | primary |                    | unsigned  | x     |

    Scenario: Car - Limited by length
        Then routability should be
            | highway | maxlength | bothw |
            | primary |           | x     |
            | primary | 1         |       |
            | primary | 5         | x     |
            | primary | unsigned  | x     |

    Scenario: Car - Limited by weight
        Then routability should be
            | highway | maxweightrating | maxweight | bothw |
            | primary |                 |           | x     |
            | primary |                 | 1         |       |
            | primary |                 | 2         | x     |
            | primary |                 | 3.5       | x     |
            | primary |                 | 35000 kg  | x     |
            | primary |                 | 8.9t      | x     |
            | primary |                 | 0.1 lbs   |       |
            | primary |                 | 2.1 st    |       |
            | primary |                 | 2.3 st    | x     |
            | primary |                 | unsigned  | x     |
            | primary | 1               |           |       |
            | primary | 2               |           | x     |
            | primary | 3.5             |           | x     |
            | primary | 35000 kg        |           | x     |
            | primary | 8.9t            |           | x     |
            | primary | 0.1 lbs         |           |       |
            | primary | 1               | 2         |       |

    Scenario: Car - Limited by axle load
        Then routability should be
            | highway | maxaxleload | maxaxleload:forward | maxaxleload:backward | forw | backw |
            | primary |             |                     |                      | x    | x     |
            | primary | 0.8         |                     |                      |      |       |
            | primary | 1.75        |                     |                      | x    | x     |
            | primary | 8.9t        |                     |                      | x    | x     |
            | primary | 1500 kg     |                     |                      |      |       |
            | primary | 1500 lbs    |                     |                      |      |       |
            | primary | unsigned    |                     |                      | x    | x     |
            | primary |             | 0.8                 |                      |      | x     |
            | primary |             |                     | 0.8                  | x    |       |
            | primary | 0.8         | 10                  |                      | x    |       |

    Scenario: Car - Axle load in short tons and pounds, near the 1750 kg limit
        Then routability should be
            | highway | maxaxleload | forw | backw |
            | primary | 1.8 st      |      |       |
            | primary | 1.9 st      |      |       |
            | primary | 1.95 st     | x    | x     |
            | primary | 2st         | x    | x     |
            | primary | 3800 lbs    |      |       |
            | primary | 3900 lbs    | x    | x     |

    Scenario: Car - Axle load on a movable bridge
        Then routability should be
            | highway | bridge  | maxaxleload | maxaxleload:forward | maxaxleload:backward | forw | backw |
            | primary | movable |             |                     |                      | x    | x     |
            | primary | movable | 0.8         |                     |                      |      |       |
            | primary | movable |             | 0.8                 |                      |      | x     |
            | primary | movable |             |                     | 0.8                  | x    |       |
            | primary | movable | 10          |                     |                      | x    | x     |
